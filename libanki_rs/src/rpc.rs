//! Thin, typed wrappers around the official Anki backend.
//!
//! The generated `Backend` methods are private to the `anki` crate's
//! `services` module, so external crates have two supported entry points:
//!
//! * the public `Backend*Service` traits (collection open/close and sync),
//! * `Backend::run_service_method(service, method, input)`, which is what the
//!   official Python/TypeScript bindings use.
//!
//! Service and method numbers below are fixed by the pinned Anki commit
//! (`d0d3522d3a27abab0b35cc192a90a85033fdc474`). They are the match arms in
//! the generated `backend.rs` for that commit. Update them together with the
//! rev in `Cargo.toml` (see README).

use anki_core::backend::Backend;
use anki_core::error::AnkiError;
use anki_core::services::{BackendCollectionService, BackendSyncService};
use anki_proto::backend::backend_error::Kind as BackendErrorKind;
use anki_proto::backend::BackendError;
use anki_proto::card_rendering::{RenderCardResponse, RenderExistingCardRequest};
use anki_proto::cards::{Card, CardId, CardIds};
use anki_proto::collection::{
    CloseCollectionRequest, OpChanges, OpChangesWithCount, OpenCollectionRequest,
};
use anki_proto::decks::{Deck, DeckId, DeckTreeNode, DeckTreeRequest, SetDeckCollapsedRequest};
use anki_proto::scheduler::{
    bury_or_suspend_cards_request::Mode as BuryMode, unbury_deck_request::Mode as UnburyMode,
    BuryOrSuspendCardsRequest, CardAnswer, GetQueuedCardsRequest, QueuedCards,
    SchedTimingTodayResponse, SchedulingStates, UnburyDeckRequest,
};
use anki_proto::sync::{
    FullUploadOrDownloadRequest, SyncAuth, SyncCollectionRequest, SyncCollectionResponse,
    SyncLoginRequest,
};
use prost::Message;

// Service indices from `Backend::run_service_method`.
#[allow(dead_code)]
const SVC_SYNC: u32 = 1;
const SVC_COLLECTION: u32 = 3;
const SVC_CARDS: u32 = 5;
const SVC_DECKS: u32 = 9;
const SVC_SCHEDULER: u32 = 13;
const SVC_CARD_RENDERING: u32 = 27;

// BackendCollectionService / BackendSyncService are called through their
// public traits, but the method numbers are listed for completeness.
#[allow(dead_code)]
const _SVC_COLLECTION_METHOD_OPEN: u32 = 0;
#[allow(dead_code)]
const _SVC_COLLECTION_METHOD_CLOSE: u32 = 1;
#[allow(dead_code)]
const _SVC_SYNC_METHOD_LOGIN: u32 = 3;
#[allow(dead_code)]
const _SVC_SYNC_METHOD_COLLECTION: u32 = 5;
#[allow(dead_code)]
const _SVC_SYNC_METHOD_FULL: u32 = 6;

// BackendCardsService
const M_CARDS_GET_CARD: u32 = 0;

// BackendDecksService
const M_DECKS_DECK_TREE: u32 = 4;
const M_DECKS_GET_DECK: u32 = 8;
const M_DECKS_SET_COLLAPSED: u32 = 11;
const M_DECKS_SET_CURRENT: u32 = 22;
const M_DECKS_GET_CURRENT: u32 = 23;

// BackendSchedulerService
const M_SCHED_GET_QUEUED: u32 = 3;
const M_SCHED_ANSWER: u32 = 4;
const M_SCHED_TIMING_TODAY: u32 = 5;
const M_SCHED_STUDIED_TODAY: u32 = 6;
const M_SCHED_RESTORE_BURIED_SUSPENDED: u32 = 12;
const M_SCHED_UNBURY_DECK: u32 = 13;
const M_SCHED_BURY_OR_SUSPEND: u32 = 14;
const M_SCHED_EMPTY_FILTERED: u32 = 15;
const M_SCHED_REBUILD_FILTERED: u32 = 16;
const M_SCHED_GET_STATES: u32 = 23;
const M_SCHED_DESCRIBE_STATES: u32 = 24;

// BackendCardRenderingService
const M_RENDER_EXISTING_CARD: u32 = 6;

// BackendCollectionService (delegating: CollectionService::Undo)
const M_COLLECTION_UNDO: u32 = 8;
const M_COLLECTION_REDO: u32 = 9;

/// Turn an `AnkiError` into the legacy bridge error text.
///
/// JSAnki matches on substrings (`FsrsParamsInvalid`, `ProtoError`,
/// `NetworkError`, `DbError`, ...), and UndoEmpty must be exact.
pub fn anki_error_string(err: AnkiError) -> String {
    match err {
        AnkiError::UndoEmpty => "UndoEmpty".to_string(),
        AnkiError::FsrsParamsInvalid => "FsrsParamsInvalid".to_string(),
        other => format!("{other:?}"),
    }
}

/// Decode the `BackendError` protobuf returned by `run_service_method` into a
/// legacy-compatible error string. The localized message is kept, with a
/// stable kind prefix that JSAnki's `friendlyError` understands.
fn backend_error_string(backend: &Backend, bytes: Vec<u8>) -> String {
    let err = BackendError::decode(bytes.as_slice()).unwrap_or_default();
    let kind = BackendErrorKind::try_from(err.kind).unwrap_or(BackendErrorKind::InvalidInput);
    match kind {
        BackendErrorKind::UndoEmpty => "UndoEmpty".to_string(),
        // Anki maps FsrsParamsInvalid to INVALID_INPUT in the protobuf error,
        // but JSAnki repairs legacy deck configs when it sees this exact token.
        // The message is produced by the same I18n instance, so compare it
        // against the localized string instead of hard-coding translations.
        BackendErrorKind::InvalidInput
            if err.message == backend.i18n().deck_config_invalid_parameters().as_ref() =>
        {
            "FsrsParamsInvalid".to_string()
        }
        BackendErrorKind::InvalidInput => format!("InvalidInput: {}", err.message),
        BackendErrorKind::DbError => format!("DbError: {}", err.message),
        BackendErrorKind::NetworkError => format!("NetworkError: {}", err.message),
        BackendErrorKind::ProtoError => format!("ProtoError: {}", err.message),
        BackendErrorKind::SyncAuthError => format!("SyncAuthError: {}", err.message),
        BackendErrorKind::SyncServerMessage => format!("SyncServerMessage: {}", err.message),
        BackendErrorKind::SyncOtherError => format!("SyncOtherError: {}", err.message),
        other => format!("{other:?}: {}", err.message),
    }
}

/// Call any `Backend*` RPC by its numeric service/method index.
pub fn rpc<Req, Resp>(backend: &Backend, service: u32, method: u32, request: &Req) -> Result<Resp, String>
where
    Req: Message,
    Resp: Message + Default,
{
    let mut input = Vec::new();
    request
        .encode(&mut input)
        .map_err(|err| format!("ProtoError: encode request: {err}"))?;
    rpc_raw(backend, service, method, &input)
}

/// Call a RPC whose request type is `generic.Empty` (or any method with no
/// fields), passing an empty input buffer.
pub fn rpc_empty<Resp>(backend: &Backend, service: u32, method: u32) -> Result<Resp, String>
where
    Resp: Message + Default,
{
    rpc_raw(backend, service, method, &[])
}

fn rpc_raw<Resp>(backend: &Backend, service: u32, method: u32, input: &[u8]) -> Result<Resp, String>
where
    Resp: Message + Default,
{
    let output = backend
        .run_service_method(service, method, input)
        .map_err(|bytes| backend_error_string(backend, bytes))?;
    Resp::decode(output.as_slice()).map_err(|err| format!("ProtoError: decode response: {err}"))
}

// ── collection / sync: public traits return AnkiError directly ─────────────

pub fn open_collection(
    backend: &Backend,
    collection_path: String,
    media_folder_path: String,
    media_db_path: String,
) -> Result<(), String> {
    BackendCollectionService::open_collection(
        backend,
        OpenCollectionRequest {
            collection_path,
            media_folder_path,
            media_db_path,
        },
    )
    .map_err(anki_error_string)
}

pub fn close_collection(backend: &Backend) -> Result<(), String> {
    BackendCollectionService::close_collection(
        backend,
        CloseCollectionRequest {
            downgrade_to_schema11: false,
        },
    )
    .map_err(anki_error_string)
}

pub fn sync_login(
    backend: &Backend,
    email: &str,
    password: &str,
    endpoint: &str,
) -> Result<SyncAuth, String> {
    let request = SyncLoginRequest {
        username: email.to_string(),
        password: password.to_string(),
        endpoint: if endpoint.is_empty() {
            None
        } else {
            Some(endpoint.to_string())
        },
    };
    BackendSyncService::sync_login(backend, request).map_err(anki_error_string)
}

pub fn sync_collection(
    backend: &Backend,
    hkey: &str,
    endpoint: &str,
) -> Result<SyncCollectionResponse, String> {
    let request = SyncCollectionRequest {
        auth: Some(SyncAuth {
            hkey: hkey.to_string(),
            endpoint: if endpoint.is_empty() {
                None
            } else {
                Some(endpoint.to_string())
            },
            io_timeout_secs: None,
        }),
        // The miniapp only needs collection data; media sync is not exposed.
        sync_media: false,
    };
    BackendSyncService::sync_collection(backend, request).map_err(anki_error_string)
}

pub fn full_sync(backend: &Backend, hkey: &str, endpoint: &str, upload: bool) -> Result<(), String> {
    let mut effective_endpoint = if endpoint.is_empty() {
        None
    } else {
        Some(endpoint.to_string())
    };
    // 官方默认地址 https://sync.ankiweb.net/ 会 308 重定向到分片 (如 sync26.ankiweb.net/)。
    // FullUploadOrDownload 不会自己跟随重定向，先用一次只读 meta 拿到新地址。
    // 注意不能用 sync_collection 探 meta：它会执行一次普通同步，把本地未同步的作答
    // 上传到服务器，随后再「强制下载」就会把刚上传的本地改动一起下载回来，表现为
    // 强制下载没有任何效果。
    if let Some(next) = probe_new_endpoint(hkey, effective_endpoint.as_deref()) {
        effective_endpoint = Some(next);
    }
    let request = FullUploadOrDownloadRequest {
        auth: Some(SyncAuth {
            hkey: hkey.to_string(),
            endpoint: effective_endpoint,
            io_timeout_secs: None,
        }),
        upload,
        server_usn: None,
    };
    BackendSyncService::full_upload_or_download(backend, request).map_err(anki_error_string)
}

/// 只读 meta 探测：返回服务器 308 重定向的新地址（没有重定向时返回 None）。
fn probe_new_endpoint(hkey: &str, endpoint: Option<&str>) -> Option<String> {
    use anki_core::sync::collection::meta::MetaRequest;
    use anki_core::sync::collection::protocol::SyncProtocol;
    use anki_core::sync::http_client::HttpSyncClient;
    use anki_core::sync::login::SyncAuth;

    let url = endpoint.and_then(|value| reqwest::Url::parse(value).ok())?;
    let runtime = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .ok()?;
    let client = reqwest::Client::builder().build().ok()?;
    let sync_client = HttpSyncClient::new(
        SyncAuth {
            hkey: hkey.to_string(),
            endpoint: Some(url),
            io_timeout_secs: None,
        },
        client,
    );
    match runtime.block_on(SyncProtocol::meta(&sync_client, MetaRequest::request())) {
        Ok(_) => None,
        Err(err) if err.code.as_u16() == 308 => Some(err.context),
        Err(_) => None,
    }
}

// ── collection ───────────────────────────────────────────────────────────────

pub fn undo(backend: &Backend) -> Result<(), String> {
    let _resp: anki_proto::collection::OpChangesAfterUndo =
        rpc_empty(backend, SVC_COLLECTION, M_COLLECTION_UNDO)?;
    Ok(())
}

pub fn redo(backend: &Backend) -> Result<(), String> {
    let _resp: anki_proto::collection::OpChangesAfterUndo =
        rpc_empty(backend, SVC_COLLECTION, M_COLLECTION_REDO)?;
    Ok(())
}

// ── cards ────────────────────────────────────────────────────────────────────

pub fn get_card(backend: &Backend, card_id: i64) -> Result<Card, String> {
    rpc(
        backend,
        SVC_CARDS,
        M_CARDS_GET_CARD,
        &CardId { cid: card_id },
    )
}

// ── decks ────────────────────────────────────────────────────────────────────

pub fn deck_tree(backend: &Backend, now: i64) -> Result<DeckTreeNode, String> {
    rpc(
        backend,
        SVC_DECKS,
        M_DECKS_DECK_TREE,
        &DeckTreeRequest { now },
    )
}

pub fn get_deck(backend: &Backend, deck_id: i64) -> Result<Deck, String> {
    rpc(
        backend,
        SVC_DECKS,
        M_DECKS_GET_DECK,
        &DeckId { did: deck_id },
    )
}

pub fn get_current_deck(backend: &Backend) -> Result<Deck, String> {
    rpc_empty(backend, SVC_DECKS, M_DECKS_GET_CURRENT)
}

pub fn set_current_deck(backend: &Backend, deck_id: i64) -> Result<(), String> {
    let _resp: OpChanges = rpc(
        backend,
        SVC_DECKS,
        M_DECKS_SET_CURRENT,
        &DeckId { did: deck_id },
    )?;
    Ok(())
}

pub fn set_deck_collapsed(backend: &Backend, deck_id: i64, collapsed: bool) -> Result<(), String> {
    let _resp: OpChanges = rpc(
        backend,
        SVC_DECKS,
        M_DECKS_SET_COLLAPSED,
        &SetDeckCollapsedRequest {
            deck_id,
            collapsed,
            // 0 = REVIEWER scope (1 would be BROWSER).
            scope: anki_proto::decks::set_deck_collapsed_request::Scope::Reviewer as i32,
        },
    )?;
    Ok(())
}

// ── scheduler ────────────────────────────────────────────────────────────────

pub fn get_queued_cards(backend: &Backend, fetch_limit: u32) -> Result<QueuedCards, String> {
    rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_GET_QUEUED,
        &GetQueuedCardsRequest {
            fetch_limit,
            intraday_learning_only: false,
        },
    )
}

pub fn answer_card(backend: &Backend, answer: CardAnswer) -> Result<(), String> {
    let _resp: OpChanges = rpc(backend, SVC_SCHEDULER, M_SCHED_ANSWER, &answer)?;
    Ok(())
}

pub fn sched_timing_today(backend: &Backend) -> Result<SchedTimingTodayResponse, String> {
    rpc_empty(backend, SVC_SCHEDULER, M_SCHED_TIMING_TODAY)
}

pub fn get_scheduling_states(backend: &Backend, card_id: i64) -> Result<SchedulingStates, String> {
    rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_GET_STATES,
        &CardId { cid: card_id },
    )
}

/// Localized "今天学习了…" sentence from the official scheduler, respecting
/// the configured day rollover and excluding manual/rescheduled revlog rows.
pub fn studied_today(backend: &Backend) -> Result<String, String> {
    let resp: anki_proto::generic::String =
        rpc_empty(backend, SVC_SCHEDULER, M_SCHED_STUDIED_TODAY)?;
    Ok(resp.val)
}

pub fn describe_next_states(
    backend: &Backend,
    states: SchedulingStates,
) -> Result<Vec<String>, String> {
    let list: anki_proto::generic::StringList =
        rpc(backend, SVC_SCHEDULER, M_SCHED_DESCRIBE_STATES, &states)?;
    Ok(list.vals)
}

pub fn bury_card(backend: &Backend, card_id: i64) -> Result<(), String> {
    let _resp: anki_proto::collection::OpChangesWithCount = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_BURY_OR_SUSPEND,
        &BuryOrSuspendCardsRequest {
            card_ids: vec![card_id],
            note_ids: Vec::new(),
            mode: BuryMode::BuryUser as i32,
        },
    )?;
    Ok(())
}

pub fn suspend_card(backend: &Backend, card_id: i64) -> Result<(), String> {
    let _resp: anki_proto::collection::OpChangesWithCount = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_BURY_OR_SUSPEND,
        &BuryOrSuspendCardsRequest {
            card_ids: vec![card_id],
            note_ids: Vec::new(),
            mode: BuryMode::Suspend as i32,
        },
    )?;
    Ok(())
}

/// Official equivalent of "unbury card": restore a buried or suspended card.
pub fn unbury_card(backend: &Backend, card_id: i64) -> Result<(), String> {
    let _resp: OpChanges = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_RESTORE_BURIED_SUSPENDED,
        &CardIds {
            cids: vec![card_id],
        },
    )?;
    Ok(())
}

/// Unbury every buried card in a deck (and its children).
pub fn unbury_deck(backend: &Backend, deck_id: i64) -> Result<(), String> {
    let _resp: OpChanges = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_UNBURY_DECK,
        &UnburyDeckRequest {
            deck_id,
            mode: UnburyMode::All as i32,
        },
    )?;
    Ok(())
}

pub fn empty_filtered_deck(backend: &Backend, deck_id: i64) -> Result<(), String> {
    let _resp: OpChanges = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_EMPTY_FILTERED,
        &DeckId { did: deck_id },
    )?;
    Ok(())
}

pub fn rebuild_filtered_deck(backend: &Backend, deck_id: i64) -> Result<u32, String> {
    let resp: OpChangesWithCount = rpc(
        backend,
        SVC_SCHEDULER,
        M_SCHED_REBUILD_FILTERED,
        &DeckId { did: deck_id },
    )?;
    Ok(resp.count)
}

// ── card rendering ───────────────────────────────────────────────────────────

pub fn render_existing_card(backend: &Backend, card_id: i64) -> Result<RenderCardResponse, String> {
    rpc(
        backend,
        SVC_CARD_RENDERING,
        M_RENDER_EXISTING_CARD,
        &RenderExistingCardRequest {
            card_id,
            browser: false,
            partial_render: false,
        },
    )
}
