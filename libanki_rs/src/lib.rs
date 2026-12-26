//! C ABI bridge from miniapp (`jsapi/src/Anki/JSAnki.cpp`) to the official
//! Anki Rust backend.
//!
//! Every exported function returns a UTF-8 JSON string allocated by Rust:
//!
//! * success: `{"ok":true}` or `{"ok":true,"data":...}`
//! * failure: `{"ok":false,"error":"..."}`
//!
//! The caller must release the pointer with `anki_free_string`. All calls are
//! serialized through a process-global mutex, matching JSAnki's own locking.

mod cards;
mod rpc;

use std::collections::HashMap;
use std::ffi::{c_char, c_int, CStr, CString};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::Path;
use std::sync::{Mutex, MutexGuard, OnceLock};

use anki_core::backend::{init_backend, Backend};
use anki_proto::backend::BackendInit;
use anki_proto::scheduler::card_answer::Rating;
use anki_proto::scheduler::CardAnswer;
use prost::Message;
use serde_json::{json, Value};

use crate::cards::{
    card_to_json, current_retrievability, find_deck_node, flatten_deck_tree, now_millis, now_secs,
    state_interval_days,
};

#[derive(Default)]
struct BridgeState {
    backend: Option<Backend>,
    /// Deck id currently selected in the backend; used to avoid redundant
    /// `set_current_deck` transactions.
    current_deck: Option<i64>,
    /// Cache of deck id -> human deck name, cleared on sync/init/destroy.
    deck_names: HashMap<i64, String>,
}

static STATE: OnceLock<Mutex<BridgeState>> = OnceLock::new();

fn state() -> &'static Mutex<BridgeState> {
    STATE.get_or_init(|| Mutex::new(BridgeState::default()))
}

/// Lock the global state, recovering from poisoning after a caught panic.
fn lock_state() -> MutexGuard<'static, BridgeState> {
    state().lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

fn panic_message(payload: Box<dyn std::any::Any + Send>) -> String {
    if let Some(text) = payload.downcast_ref::<&str>() {
        (*text).to_string()
    } else if let Some(text) = payload.downcast_ref::<String>() {
        text.clone()
    } else {
        "unknown panic".to_string()
    }
}

/// Serialize a response value and hand ownership to C.
fn respond(result: Result<Value, String>) -> *mut c_char {
    let value = match result {
        Ok(value) => value,
        Err(error) => json!({ "ok": false, "error": error }),
    };
    let text = value.to_string();
    match CString::new(text) {
        Ok(c_string) => c_string.into_raw(),
        Err(_) => CString::new("{\"ok\":false,\"error\":\"interior NUL in response\"}")
            .expect("static JSON has no NUL")
            .into_raw(),
    }
}

/// Run a fallible response builder, turning panics into an error response
/// instead of unwinding across the C ABI.
fn ffi_guard<F>(build: F) -> *mut c_char
where
    F: FnOnce() -> Result<Value, String>,
{
    match catch_unwind(AssertUnwindSafe(build)) {
        Ok(result) => respond(result),
        Err(payload) => respond(Err(format!(
            "panic in libanki bridge: {}",
            panic_message(payload)
        ))),
    }
}

fn ok_empty() -> Value {
    json!({ "ok": true })
}

fn ok_data(data: Value) -> Value {
    json!({ "ok": true, "data": data })
}

fn cstr_arg(pointer: *const c_char, name: &str) -> Result<String, String> {
    if pointer.is_null() {
        return Err(format!("null argument: {name}"));
    }
    let value = unsafe { CStr::from_ptr(pointer) };
    Ok(value.to_string_lossy().into_owned())
}

fn with_backend<T>(
    callback: impl FnOnce(&mut BridgeState, &Backend) -> Result<T, String>,
) -> Result<T, String> {
    let mut guard = lock_state();
    let state = &mut *guard;
    let backend = state
        .backend
        .clone()
        .ok_or_else(|| "anki backend not initialized".to_string())?;
    callback(state, &backend)
}

/// Select a deck in the backend (which rebuilds the study queues).
fn ensure_current_deck(
    state: &mut BridgeState,
    backend: &Backend,
    deck_id: i64,
) -> Result<i64, String> {
    let selected = if deck_id > 0 {
        deck_id
    } else {
        rpc::get_current_deck(backend)?.id
    };
    if state.current_deck != Some(selected) {
        rpc::set_current_deck(backend, selected)?;
        state.current_deck = Some(selected);
    }
    Ok(selected)
}

fn queue_counts(queued: &anki_proto::scheduler::QueuedCards) -> (u32, u32, u32) {
    (
        queued.new_count,
        queued.learning_count,
        queued.review_count,
    )
}

// ── lifecycle ────────────────────────────────────────────────────────────────

/// `anki_init(collection_path, lang)`.
///
/// Returns `{"ok":true}` on success. Any open failure is prefixed with
/// `open collection failed` so JSAnki's `friendlyError` maps it.
#[no_mangle]
pub extern "C" fn anki_init(
    collection_path: *const c_char,
    lang: *const c_char,
) -> *mut c_char {
    ffi_guard(|| {
        let path = cstr_arg(collection_path, "collection_path")?;
        if path.is_empty() {
            return Err("open collection failed: empty collection path".to_string());
        }
        let lang = if lang.is_null() {
            String::new()
        } else {
            cstr_arg(lang, "lang")?
        };

        // The old bridge always used Chinese plus an English fallback. Keep
        // that default when the caller passes an empty language.
        let mut preferred_langs = Vec::new();
        if lang.is_empty() {
            preferred_langs.push("zh-CN".to_string());
        } else {
            preferred_langs.push(lang);
        }
        if !preferred_langs
            .iter()
            .any(|entry| entry.eq_ignore_ascii_case("en"))
        {
            preferred_langs.push("en".to_string());
        }

        let init = BackendInit {
            preferred_langs,
            locale_folder_path: String::new(),
            server: false,
        };
        let mut init_bytes = Vec::new();
        init.encode(&mut init_bytes)
            .map_err(|err| format!("init backend encode failed: {err}"))?;
        let new_backend = init_backend(&init_bytes)
            .map_err(|err| format!("open collection failed: init backend: {err}"))?;

        // Media files are not used by the miniapp, but the backend needs
        // stable paths for media-aware operations (e.g. full sync). Derive
        // the standard mobile layout next to the collection file.
        let parent = Path::new(&path)
            .parent()
            .filter(|parent| !parent.as_os_str().is_empty())
            .map(|parent| parent.to_path_buf())
            .unwrap_or_else(|| std::path::PathBuf::from("."));
        let media_folder = parent.join("collection.media");
        let media_db = parent.join("collection.media.db2");

        let mut guard = lock_state();
        let state = &mut *guard;

        // Re-initializing without an explicit destroy: close the old handle.
        if let Some(old_backend) = state.backend.take() {
            let _ = rpc::close_collection(&old_backend);
        }
        state.current_deck = None;
        state.deck_names.clear();

        rpc::open_collection(
            &new_backend,
            path,
            media_folder.to_string_lossy().into_owned(),
            media_db.to_string_lossy().into_owned(),
        )
        .map_err(|err| format!("open collection failed: {err}"))?;

        state.current_deck = rpc::get_current_deck(&new_backend).ok().map(|deck| deck.id);
        state.backend = Some(new_backend);
        Ok(ok_empty())
    })
}

/// Close the collection and release the backend. Returns 0 for compatibility
/// with the historical `int anki_destroy(void)` symbol.
#[no_mangle]
pub extern "C" fn anki_destroy() -> c_int {
    let result = catch_unwind(AssertUnwindSafe(|| {
        let mut guard = lock_state();
        let state = &mut *guard;
        if let Some(backend) = state.backend.take() {
            let _ = rpc::close_collection(&backend);
        }
        state.current_deck = None;
        state.deck_names.clear();
    }));
    if result.is_err() {
        // Never unwind across the C ABI; the next init recovers state.
        let mut guard = lock_state();
        guard.backend = None;
        guard.current_deck = None;
        guard.deck_names.clear();
    }
    0
}

/// Free a string returned by any `anki_*` function. Passing null is a no-op.
#[no_mangle]
pub extern "C" fn anki_free_string(pointer: *mut c_char) {
    if pointer.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        drop(CString::from_raw(pointer));
    }));
}

// ── decks & counts ───────────────────────────────────────────────────────────

/// Deck tree as a flat array. Fields: id, name (leaf), depth (zero-based),
/// collapsed, filtered, newCount, learnCount, reviewCount, plus uncapped
/// counts. JSAnki currently builds its deck list from SQLite, but this keeps
/// the historical symbol useful for future callers.
#[no_mangle]
pub extern "C" fn anki_get_decks() -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let tree = rpc::deck_tree(backend, now_secs())?;
            Ok(ok_data(flatten_deck_tree(&tree)))
        })
    })
}

fn due_cards_json(state: &mut BridgeState, backend: &Backend, deck_id: i64, fetch_limit: u32) -> Result<Value, String> {
    ensure_current_deck(state, backend, deck_id)?;
    let queued = rpc::get_queued_cards(backend, fetch_limit)?;
    let counts = queue_counts(&queued);
    let mut result = Vec::with_capacity(queued.cards.len());
    for queued_card in &queued.cards {
        let Some(card) = queued_card.card.as_ref() else {
            continue;
        };
        let deck_hint = queued_card
            .context
            .as_ref()
            .map(|context| context.deck_name.as_str());
        result.push(card_to_json(
            backend,
            &mut state.deck_names,
            card,
            Some(counts),
            deck_hint,
        )?);
    }
    Ok(ok_data(Value::Array(result)))
}

/// Due cards for a deck, with the same JSON shape used by the old bridge.
/// The old bridge fetched the whole queue (usize::MAX); the RPC takes u32.
#[no_mangle]
pub extern "C" fn anki_get_due_cards(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|state, backend| due_cards_json(state, backend, deck_id, u32::MAX))
    })
}

/// Fetch only the first `limit` queued cards. Avoids rendering the whole queue
/// when the review page just needs the next card after the excluded one.
#[no_mangle]
pub extern "C" fn anki_get_due_cards_limit(deck_id: i64, limit: u32) -> *mut c_char {
    ffi_guard(|| {
        let fetch_limit = limit.max(1);
        with_backend(|state, backend| due_cards_json(state, backend, deck_id, fetch_limit))
    })
}

/// `{"new":N,"learn":N,"review":N}` for a deck. Fetch limit 0 asks the
/// backend for counts only.
#[no_mangle]
pub extern "C" fn anki_get_due_counts(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|state, backend| {
            ensure_current_deck(state, backend, deck_id)?;
            let queued = rpc::get_queued_cards(backend, 0)?;
            let (new_count, learning_count, review_count) = queue_counts(&queued);
            Ok(ok_data(json!({
                "new": new_count,
                "learn": learning_count,
                "review": review_count,
            })))
        })
    })
}

/// First queued card for a deck, or `data:null` when the queue is empty.
#[no_mangle]
pub extern "C" fn anki_get_next_card(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|state, backend| {
            ensure_current_deck(state, backend, deck_id)?;
            let queued = rpc::get_queued_cards(backend, 1)?;
            let counts = queue_counts(&queued);
            let Some(queued_card) = queued.cards.first() else {
                return Ok(ok_data(Value::Null));
            };
            let Some(card) = queued_card.card.as_ref() else {
                return Ok(ok_data(Value::Null));
            };
            let deck_hint = queued_card
                .context
                .as_ref()
                .map(|context| context.deck_name.as_str());
            let json = card_to_json(
                backend,
                &mut state.deck_names,
                card,
                Some(counts),
                deck_hint,
            )?;
            Ok(ok_data(json))
        })
    })
}

/// A single card by id (with question/answer/css rendered).
#[no_mangle]
pub extern "C" fn anki_get_card(card_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|state, backend| {
            let card = rpc::get_card(backend, card_id)?;
            let json = card_to_json(backend, &mut state.deck_names, &card, None, None)?;
            Ok(ok_data(json))
        })
    })
}

// ── answering & queue operations ─────────────────────────────────────────────

/// Answer a card. `ease` is 1..=4 (Again/Hard/Good/Easy).
///
/// The old bridge required a prior `get_next_card` because it answered from
/// a CARD_CACHE. This implementation asks the backend for the current
/// scheduling states directly, so it works with or without priming.
#[no_mangle]
pub extern "C" fn anki_answer_card(card_id: i64, ease: u8) -> *mut c_char {
    answer_card_impl(card_id, ease, 0)
}

/// Same as `anki_answer_card`, but records the time spent on the card in the
/// revlog through the backend's own transaction (avoids a second SQLite
/// connection touching the same WAL database).
#[no_mangle]
pub extern "C" fn anki_answer_card_with_time(card_id: i64, ease: u8, elapsed_ms: i64) -> *mut c_char {
    let millis = elapsed_ms.clamp(0, 3_600_000) as u32;
    answer_card_impl(card_id, ease, millis)
}

fn answer_card_impl(card_id: i64, ease: u8, milliseconds_taken: u32) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let rating = match ease {
                1 => Rating::Again,
                2 => Rating::Hard,
                3 => Rating::Good,
                4 => Rating::Easy,
                other => return Err(format!("invalid ease: {other}")),
            };
            let states = rpc::get_scheduling_states(backend, card_id)?;
            let current_state = states
                .current
                .clone()
                .ok_or_else(|| "missing current scheduling state".to_string())?;
            let new_state = match ease {
                1 => states.again.clone(),
                2 => states.hard.clone(),
                3 => states.good.clone(),
                4 => states.easy.clone(),
                _ => None,
            }
            .ok_or_else(|| "missing next scheduling state".to_string())?;

            // Button labels and interval are derived from the pre-answer
            // states, so nothing fails after the answer has been committed.
            let labels = rpc::describe_next_states(backend, states).unwrap_or_default();
            let next_text = labels
                .get(usize::from(ease.saturating_sub(1)))
                .cloned()
                .unwrap_or_default();
            let next_ivl_days = state_interval_days(&new_state);
            let retrievability = rpc::get_card(backend, card_id)
                .ok()
                .and_then(|card| current_retrievability(&card, now_secs()));

            let answer = CardAnswer {
                card_id,
                current_state: Some(current_state),
                new_state: Some(new_state),
                rating: rating as i32,
                answered_at_millis: now_millis(),
                milliseconds_taken,
            };
            rpc::answer_card(backend, answer)?;

            let mut data = json!({
                "card_id": card_id,
                "next_ivl_days": next_ivl_days,
                "next_text": next_text,
            });
            if let Some(retrievability) = retrievability {
                data["retrievability"] = json!(retrievability);
            }
            Ok(ok_data(data))
        })
    })
}

/// Next-interval labels for the four answer buttons (Again/Hard/Good/Easy).
/// Data: `{"labels":["...","...","...","..."]}`.
#[no_mangle]
pub extern "C" fn anki_get_next_labels(card_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let states = rpc::get_scheduling_states(backend, card_id)?;
            let labels = rpc::describe_next_states(backend, states).unwrap_or_default();
            Ok(ok_data(json!({ "labels": labels })))
        })
    })
}

/// Localized study-summary sentence for the deck browser bottom line.
#[no_mangle]
pub extern "C" fn anki_studied_today() -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let text = rpc::studied_today(backend)?;
            Ok(ok_data(json!({ "text": text })))
        })
    })
}

#[no_mangle]
pub extern "C" fn anki_suspend_card(card_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::suspend_card(backend, card_id)?;
            Ok(ok_empty())
        })
    })
}

#[no_mangle]
pub extern "C" fn anki_bury_card(card_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::bury_card(backend, card_id)?;
            Ok(ok_empty())
        })
    })
}

/// Undo the last operation. Returns `error:"UndoEmpty"` when the undo queue
/// is empty, which JSAnki treats as `false` rather than an exception.
#[no_mangle]
pub extern "C" fn anki_undo_answer() -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::undo(backend)?;
            Ok(ok_empty())
        })
    })
}

/// Redo the last undone operation. Returns `error:"UndoEmpty"` when the redo
/// queue is empty.
#[no_mangle]
pub extern "C" fn anki_redo() -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::redo(backend)?;
            Ok(ok_empty())
        })
    })
}

// ── extra queue / deck operations (requested for future UI work) ────────────

/// Restore a buried or suspended card. Official equivalent:
/// `SchedulerService::RestoreBuriedAndSuspendedCards(CardIds)`.
#[no_mangle]
pub extern "C" fn anki_unbury_card(card_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::unbury_card(backend, card_id)?;
            Ok(ok_empty())
        })
    })
}

/// Unbury all buried cards in a deck and its children. Official equivalent:
/// `SchedulerService::UnburyDeck(UnburyDeckRequest{mode: ALL})`.
#[no_mangle]
pub extern "C" fn anki_unbury_deck(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::unbury_deck(backend, deck_id)?;
            Ok(ok_empty())
        })
    })
}

/// Rebuild a filtered deck. Data: `{"count":N}` (cards gathered).
#[no_mangle]
pub extern "C" fn anki_rebuild_filtered_deck(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let count = rpc::rebuild_filtered_deck(backend, deck_id)?;
            Ok(ok_data(json!({ "count": count })))
        })
    })
}

/// Empty a filtered deck (return cards to their home decks).
#[no_mangle]
pub extern "C" fn anki_empty_filtered_deck(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::empty_filtered_deck(backend, deck_id)?;
            Ok(ok_empty())
        })
    })
}

/// Persist a deck's collapsed state in the reviewer scope. Official
/// equivalent: `DecksService::SetDeckCollapsed` with scope REVIEWER.
#[no_mangle]
pub extern "C" fn anki_set_deck_collapsed(deck_id: i64, collapsed: c_int) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            rpc::set_deck_collapsed(backend, deck_id, collapsed != 0)?;
            Ok(ok_empty())
        })
    })
}

/// Read a deck's reviewer-scope collapsed state from the deck tree.
/// Data: `{"deck_id":N,"collapsed":true|false}`. (`anki_get_decks` also
/// includes `collapsed` for every node.)
#[no_mangle]
pub extern "C" fn anki_get_deck_collapsed(deck_id: i64) -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let tree = rpc::deck_tree(backend, now_secs())?;
            let node = find_deck_node(&tree, deck_id)
                .ok_or_else(|| format!("deck not found: {deck_id}"))?;
            Ok(ok_data(json!({
                "deck_id": deck_id,
                "collapsed": node.collapsed,
            })))
        })
    })
}

// ── sync ─────────────────────────────────────────────────────────────────────

fn require_hkey(hkey: &str) -> Result<&str, String> {
    let trimmed = hkey.trim();
    if trimmed.is_empty() {
        return Err("not logged in".to_string());
    }
    Ok(trimmed)
}

/// `anki_sync_login(url, email, password)` -> data `{hkey, endpoint}`.
#[no_mangle]
pub extern "C" fn anki_sync_login(
    url: *const c_char,
    email: *const c_char,
    password: *const c_char,
) -> *mut c_char {
    ffi_guard(|| {
        let url = cstr_arg(url, "url")?;
        let email = cstr_arg(email, "email")?;
        let password = cstr_arg(password, "password")?;
        with_backend(|_state, backend| {
            let auth = rpc::sync_login(backend, &email, &password, &url)?;
            Ok(ok_data(json!({
                "hkey": auth.hkey,
                "endpoint": auth.endpoint.unwrap_or_default(),
            })))
        })
    })
}

/// Normal sync (`SyncCollection`, collection only, no media sync).
#[no_mangle]
pub extern "C" fn anki_sync_normal(
    hkey: *const c_char,
    endpoint: *const c_char,
) -> *mut c_char {
    ffi_guard(|| {
        let hkey = cstr_arg(hkey, "hkey")?;
        let endpoint = cstr_arg(endpoint, "endpoint")?;
        let hkey = require_hkey(&hkey)?;
        with_backend(|state, backend| {
            let response = rpc::sync_collection(backend, hkey, endpoint.trim())?;
            if response.required != 0 {
                return Err(format!(
                    "FullSyncRequired:{}:{}",
                    response.required, response.server_message
                ));
            }
            state.deck_names.clear();
            // Sync may replace the current deck; refresh it lazily next call.
            state.current_deck = None;
            Ok(ok_empty())
        })
    })
}

/// Full download from the sync server (replaces the local collection).
#[no_mangle]
pub extern "C" fn anki_sync_full(hkey: *const c_char, endpoint: *const c_char) -> *mut c_char {
    ffi_guard(|| {
        let hkey = cstr_arg(hkey, "hkey")?;
        let endpoint = cstr_arg(endpoint, "endpoint")?;
        let hkey = require_hkey(&hkey)?;
        with_backend(|state, backend| {
            rpc::full_sync(backend, hkey, endpoint.trim(), false)?;
            state.deck_names.clear();
            state.current_deck = None;
            Ok(ok_empty())
        })
    })
}

/// Full upload to the sync server (replaces the remote collection).
#[no_mangle]
pub extern "C" fn anki_sync_upload(hkey: *const c_char, endpoint: *const c_char) -> *mut c_char {
    ffi_guard(|| {
        let hkey = cstr_arg(hkey, "hkey")?;
        let endpoint = cstr_arg(endpoint, "endpoint")?;
        let hkey = require_hkey(&hkey)?;
        with_backend(|state, backend| {
            rpc::full_sync(backend, hkey, endpoint.trim(), true)?;
            state.deck_names.clear();
            state.current_deck = None;
            Ok(ok_empty())
        })
    })
}

// ── debug ────────────────────────────────────────────────────────────────────

/// Debug state. Data always contains `days_elapsed`; also includes
/// `current_deck_name` when it can be read.
#[no_mangle]
pub extern "C" fn anki_debug_state() -> *mut c_char {
    ffi_guard(|| {
        with_backend(|_state, backend| {
            let timing = rpc::sched_timing_today(backend)?;
            let mut data = json!({ "days_elapsed": timing.days_elapsed });
            if let Ok(deck) = rpc::get_current_deck(backend) {
                data["current_deck_name"] = json!(deck.name);
            }
            Ok(ok_data(data))
        })
    })
}
