//! Card rendering and JSON shaping compatible with `JSAnki.cpp`.

use std::collections::HashMap;
use std::time::{SystemTime, UNIX_EPOCH};

use anki_core::backend::Backend;
use anki_proto::card_rendering::rendered_template_node::Value as RenderedNodeValue;
use anki_proto::card_rendering::RenderedTemplateNode;
use anki_proto::cards::Card;
use anki_proto::scheduler::scheduling_state::{self, filtered, normal};
use anki_proto::scheduler::SchedulingState;
use serde_json::{json, Value};

use crate::rpc;

pub fn now_secs() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

pub fn now_millis() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as i64)
        .unwrap_or(0)
}

/// Flatten the rendered template nodes the same way Anki's browser/CSV export
/// does: plain text plus the current text of any unrendered replacement.
pub fn nodes_to_string(nodes: &[RenderedTemplateNode]) -> String {
    let mut out = String::new();
    for node in nodes {
        match &node.value {
            Some(RenderedNodeValue::Text(text)) => out.push_str(text),
            Some(RenderedNodeValue::Replacement(replacement)) => {
                out.push_str(&replacement.current_text)
            }
            None => {}
        }
    }
    out
}

pub fn deck_name_cached(
    backend: &Backend,
    cache: &mut HashMap<i64, String>,
    deck_id: i64,
) -> Result<String, String> {
    if let Some(name) = cache.get(&deck_id) {
        return Ok(name.clone());
    }
    let deck = rpc::get_deck(backend, deck_id)?;
    cache.insert(deck_id, deck.name.clone());
    Ok(deck.name)
}

/// Build the card JSON object expected by `JSAnki.cpp`'s `cardFromJson`.
///
/// Keys are the snake_case names the old bridge used (`ctype`, `deck_name`,
/// `ivl`, ...). The deck's due counts are attached as `new_count`,
/// `learning_count` and `review_count` when they are known, which the
/// front-end uses as a fallback when `getDueCount` fails.
pub fn card_to_json(
    backend: &Backend,
    deck_cache: &mut HashMap<i64, String>,
    card: &Card,
    counts: Option<(u32, u32, u32)>,
    deck_name_hint: Option<&str>,
) -> Result<Value, String> {
    let deck_name = match deck_name_hint {
        Some(name) if !name.is_empty() => name.to_string(),
        _ => deck_name_cached(backend, deck_cache, card.deck_id)?,
    };

    let rendered = rpc::render_existing_card(backend, card.id)?;
    let question = nodes_to_string(&rendered.question_nodes);
    let answer = nodes_to_string(&rendered.answer_nodes);

    let mut obj = json!({
        "id": card.id,
        "ctype": card.ctype,
        "deck_name": deck_name,
        "deck_id": card.deck_id,
        "question": question,
        "answer": answer,
        "css": rendered.css,
        "reps": card.reps,
        "lapses": card.lapses,
        "ivl": card.interval,
        "due": card.due,
        "queue": card.queue,
    });
    if let Some((new_count, learning_count, review_count)) = counts {
        obj["new_count"] = json!(new_count);
        obj["learning_count"] = json!(learning_count);
        obj["review_count"] = json!(review_count);
    }
    Ok(obj)
}

/// Interval in days of the state that would result from the chosen rating.
/// Mirrors the answer button interval: learning steps are in seconds and show
/// as 0 days; review states carry `scheduled_days`.
pub fn state_interval_days(state: &SchedulingState) -> i64 {
    fn normal_days(normal_state: &anki_proto::scheduler::scheduling_state::Normal) -> i64 {
        match normal_state.kind.as_ref() {
            Some(normal::Kind::New(_)) => 0,
            Some(normal::Kind::Learning(learning)) => (learning.scheduled_secs / 86_400) as i64,
            Some(normal::Kind::Review(review)) => review.scheduled_days as i64,
            Some(normal::Kind::Relearning(relearning)) => relearning
                .review
                .as_ref()
                .map(|review| review.scheduled_days as i64)
                .unwrap_or(0),
            None => 0,
        }
    }

    match state.kind.as_ref() {
        Some(scheduling_state::Kind::Normal(normal_state)) => normal_days(normal_state),
        Some(scheduling_state::Kind::Filtered(filtered_state)) => match filtered_state.kind.as_ref() {
            Some(filtered::Kind::Preview(preview)) => (preview.scheduled_secs / 86_400) as i64,
            Some(filtered::Kind::Rescheduling(rescheduling)) => rescheduling
                .original_state
                .as_ref()
                .map(normal_days)
                .unwrap_or(0),
            None => 0,
        },
        None => 0,
    }
}

/// Current FSRS retrievability of a card, if it has a memory state and a last
/// review time. Evaluated before the answer is applied.
pub fn current_retrievability(card: &Card, now_secs: i64) -> Option<f32> {
    let memory = card.memory_state.as_ref()?;
    let last_review = card.last_review_time_secs?;
    let elapsed_days = ((now_secs - last_review).max(0) as f32) / 86_400.0;
    let decay = card.decay.unwrap_or(fsrs::FSRS5_DEFAULT_DECAY);
    let state = fsrs::MemoryState {
        stability: memory.stability,
        difficulty: memory.difficulty,
    };
    let value = fsrs::current_retrievability(state, elapsed_days, decay);
    value.is_finite().then_some(value)
}

/// Convert a proto deck tree into the flat array returned by `anki_get_decks`.
/// The virtual root (deck_id 0) is skipped; `depth` is zero-based like
/// JSAnki's own SQLite deck list.
pub fn flatten_deck_tree(root: &anki_proto::decks::DeckTreeNode) -> Value {
    fn push_node(node: &anki_proto::decks::DeckTreeNode, out: &mut Vec<Value>) {
        for child in &node.children {
            out.push(json!({
                "id": child.deck_id,
                "name": child.name,
                "depth": child.level.saturating_sub(1),
                "collapsed": child.collapsed,
                "filtered": child.filtered,
                "newCount": child.new_count,
                "learnCount": child.learn_count,
                "reviewCount": child.review_count,
                "newCountUncapped": child.new_uncapped,
                "reviewCountUncapped": child.review_uncapped,
            }));
            push_node(child, out);
        }
    }
    let mut out = Vec::new();
    push_node(root, &mut out);
    Value::Array(out)
}

/// Find a node by deck id in a deck tree (iterative to avoid deep recursion).
pub fn find_deck_node(
    root: &anki_proto::decks::DeckTreeNode,
    deck_id: i64,
) -> Option<anki_proto::decks::DeckTreeNode> {
    let mut stack: Vec<&anki_proto::decks::DeckTreeNode> = vec![root];
    while let Some(node) = stack.pop() {
        if node.deck_id == deck_id {
            return Some(node.clone());
        }
        for child in &node.children {
            stack.push(child);
        }
    }
    None
}
