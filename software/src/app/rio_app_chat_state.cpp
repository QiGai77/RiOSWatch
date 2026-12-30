// Chat, voice-turn lifecycle, profile requests and text validation.
#include "rio_app_internal.h"

namespace rio_app_detail {
bool visible_text(const char *p, size_t n, bool lines) {
    if (!p || !has_nul(p, n) || !*p)
        return false;
    bool nonspace = false;
    for (const char *q = p; *q; ++q)
        if (*q != ' ')
            nonspace = true;
    if (!nonspace)
        return false;
    const auto *q = reinterpret_cast<const unsigned char *>(p);
    while (*q) {
        uint32_t cp = *q++;
        unsigned more = 0, min = 0;
        if (cp < 0x80) {
            if (lines && cp == 10)
                continue;
            if (cp < 0x20 || cp == 0x7f)
                return false;
            continue;
        }
        if ((cp & 0xe0) == 0xc0) {
            cp &= 31;
            more = 1;
            min = 0x80;
        } else if ((cp & 0xf0) == 0xe0) {
            cp &= 15;
            more = 2;
            min = 0x800;
        } else if ((cp & 0xf8) == 0xf0) {
            cp &= 7;
            more = 3;
            min = 0x10000;
        } else
            return false;
        while (more--) {
            if (!*q || (*q & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (*q++ & 63);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || (cp >= 0x80 && cp <= 0x9f) ||
            (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2028 && cp <= 0x202e) ||
            (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff)
            return false;
    }
    return true;
}
bool clean_chat_copy(char *dst, size_t cap, const char *src) {
    return rio_chat_text::copy(dst, cap, src, false, true) == rio_chat_text::Copy::Complete &&
           visible_text(dst, cap);
}
void append_bubble(RioChatRole role, const char *text) {
    if (app_state.model.chat_count == RIO_MAX_CHAT_MESSAGES) {
        std::memmove(app_state.model.chat, app_state.model.chat + 1,
                     (RIO_MAX_CHAT_MESSAGES - 1) * sizeof(app_state.model.chat[0]));
        app_state.model.chat_count--;
    }
    auto &slot = app_state.model.chat[app_state.model.chat_count++];
    slot = {};
    slot.role = role;
    std::snprintf(slot.text, sizeof slot.text, "%s", text);
    app_state.view.dirty = true;
}
void append_chat(RioChatRole role, const char *text) {
    // The exact submitted user text can exceed one bubble. Split by complete
    // code points rather than showing a silently shortened transcript.
    if (role == RIO_CHAT_USER) {
        char clean[513]{};
        if (!clean_chat_copy(clean, sizeof clean, text))
            return;
        for (const char *p = clean; *p;) {
            size_t n = rio_chat_text::prefix(p, RIO_CHAT_TEXT - 1);
            if (!n)
                return;
            char chunk[RIO_CHAT_TEXT]{};
            std::memcpy(chunk, p, n);
            append_bubble(role, chunk);
            p += n;
        }
    } else {
        char clean[RIO_CHAT_TEXT]{};
        if (rio_chat_text::copy(clean, sizeof clean, text, true, true, role == RIO_CHAT_RIO) !=
                rio_chat_text::Copy::Invalid &&
            visible_text(clean, sizeof clean, role == RIO_CHAT_RIO))
            append_bubble(role, clean);
        else if (role == RIO_CHAT_RIO)
            append_bubble(RIO_CHAT_NOTICE, "Reply text unavailable");
    }
}
void profile_preferences_wire(char (&wire)[180]) {
    const char *languages[] = {"zh", "en", "ja"};
    const char *names[] = {"Qi", "Qi Gai", "Friend"};
    const char *roles[] = {"Personal assistant", "Code reviewer", "Study coach"};
    const char *tones[] = {"Concise", "Direct", "Warm"};
    const char *voices[] = {"stella", "tide"};
    snprintf(wire, sizeof wire, "preferences\n%s\n%s\n%s\n%s\n%s", names[app_state.model.ui_name],
             languages[app_state.model.ui_language], roles[app_state.model.ui_persona],
             tones[app_state.model.ui_tone], voices[app_state.model.ui_voice]);
}
bool finish_chat(bool ok, const char *text, const char *status) {
    if (!app_state.model.chat_busy || !app_state.model.chat_turn)
        return false;
    app_state.model.chat_busy = false;
    app_state.model.chat_turn = 0;
    std::memset(app_state.model.chat_outgoing, 0, sizeof app_state.model.chat_outgoing);
    if (app_state.model.profile_busy) {
        app_state.model.profile_busy = false;
        if (app_state.model.profile_action_request_id) {
            auto *retry = schedule_retry(app_state.model.profile_action_request_id);
            app_state.model.profile_action_request_id = app_state.model.profile_action_origin_epoch = 0;
            const char *expected =
                retry && retry->kind == 1 ? "action\ndaily_reminder" : "action\nweekly_reminder";
            if (retry && ok && text && !std::strcmp(text, expected)) {
                *retry = {};
                strcopy(app_state.model.chat_status, "Saved on gateway");
            } else
                strcopy(app_state.model.chat_status, "Save unconfirmed; retry same");
            app_state.view.dirty = true;
            return true;
        }
        strcopy(app_state.model.chat_status, ok ? "Saved" : "Save failed");
        if (ok && text) {
            if (!std::strncmp(text, "model\n", 6)) {
                const char *mid = std::strchr(text + 6, '\n');
                if (mid) {
                    std::snprintf(app_state.model.chat_base, sizeof app_state.model.chat_base, "%.*s",
                                  int(mid - text - 6), text + 6);
                    strcopy(app_state.model.chat_model, mid + 1);
                }
            } else if (!std::strncmp(text, "style\n", 6))
                strcopy(app_state.model.chat_style, text + 6);
            else if (!std::strncmp(text, "preferences\n", 12)) {
                // The gateway echoes the exact saved preferences. A delayed response
                // must not acknowledge newer onboarding edits that were never sent.
                char desired[180];
                profile_preferences_wire(desired);
                if (app_state.model.profile_configured && !std::strcmp(text, desired)) {
                    app_state.model.profile_pending_sync = false;
                    app_state.connection.profile_sync_epoch = app_state.model.service_epoch;
                    strcopy(app_state.model.chat_style, "Saved personal style");
                } else if (app_state.model.profile_pending_sync &&
                           app_state.connection.profile_sync_epoch != app_state.model.service_epoch) {
                    strcopy(app_state.model.chat_status, "Saving newer settings");
                } else
                    strcopy(app_state.model.chat_status, "Profile confirmation mismatch");
            } else if (!std::strcmp(text, "reset"))
                app_state.model.chat_base[0] = app_state.model.chat_model[0] = 0;
            else if (!std::strncmp(text, "action\n", 7))
                strcopy(app_state.model.chat_status, "Saved on gateway");
        }
        app_state.view.dirty = true;
        return true;
    }
    if (ok)
        append_chat(RIO_CHAT_RIO, text && *text ? text : status);
    else
        append_chat(RIO_CHAT_NOTICE, status && *status ? status : "Model unavailable");
    strcopy(app_state.model.chat_status,
            status && *status ? status : (ok ? "DeepSeek" : "Model unavailable"));
    app_state.model.state = app_state.model.approval_valid
                                ? RIO_APPROVAL
                                : (app_state.model.online || app_state.model.demo ? RIO_IDLE : RIO_OFFLINE);
    update_background_state();
    app_state.view.dirty = true;
    return true;
}
bool chat_send_impl() {
    char clean[513]{};
    if (app_state.chat.chat_draft_invalid ||
        !clean_chat_copy(clean, sizeof clean, app_state.model.chat_draft)) {
        strcopy(app_state.model.chat_status, "Enter a valid message");
        app_state.view.dirty = true;
        return false;
    }
    if (app_state.model.chat_busy) {
        strcopy(app_state.model.chat_status, "RIO is still responding");
        app_state.view.dirty = true;
        return false;
    }
    if (app_state.model.demo) {
        append_chat(RIO_CHAT_USER, clean);
        append_chat(RIO_CHAT_NOTICE, "Demo only - connect RIO gateway for a real reply");
        app_state.model.chat_draft[0] = 0;
        strcopy(app_state.model.chat_status, "Demo - not sent to model");
        app_state.view.dirty = true;
        return true;
    }
    if (!app_state.model.online || !app_state.connection.hook) {
        append_chat(RIO_CHAT_NOTICE, "Connect RIO gateway to chat");
        strcopy(app_state.model.chat_status, "Gateway offline");
        app_state.view.dirty = true;
        return false;
    }
    strcopy(app_state.model.chat_outgoing, clean);
    app_state.model.chat_draft[0] = 0;
    append_chat(RIO_CHAT_USER, clean);
    app_state.model.chat_busy = true;
    app_state.model.chat_turn = 0;
    strcopy(app_state.model.chat_status, "RIO is thinking…");
    app_state.model.state = RIO_THINKING;
    app_state.view.dirty = true;
    request(RIO_ACT_CHAT_SEND, 0);
    return true;
}
bool begin_conversation() {
    if (app_state.model.conversation_active)
        return false;
    if (app_state.chat.next_conversation_id == UINT32_MAX)
        return false;
    app_state.chat.conversation_id = ++app_state.chat.next_conversation_id;
    app_state.chat.voice_reply_recorded = false;
    app_state.model.conversation_active = true;
    app_state.view.dirty = true;
    return true;
}
void end_conversation() {
    app_state.model.conversation_active = false;
    app_state.chat.conversation_id = 0;
    app_state.model.speech_active = false;
    app_state.model.state = app_state.model.approval_valid
                                ? RIO_APPROVAL
                                : (app_state.model.online || app_state.model.demo ? RIO_IDLE : RIO_OFFLINE);
    app_state.view.dirty = true;
}
} // namespace rio_app_detail

using namespace rio_app_detail;
extern "C" {
static void feedback_impl(RioState state, const char *status, const char *transcript, bool speaking) {
    app_state.model.state = app_state.model.approval_valid ? RIO_APPROVAL : state;
    app_state.model.speech_active = speaking || state == RIO_LISTENING;
    // Voice transport buffers are larger than these watch labels. A byte-wise
    // copy could cut a multibyte character, including Mandarin subtitles.
    (void)rio_chat_text::copy(app_state.model.status, sizeof app_state.model.status, status ? status : "",
                              true);
    (void)rio_chat_text::copy(app_state.model.transcript, sizeof app_state.model.transcript,
                              transcript ? transcript : "", true, false, true);
    app_state.view.dirty = true;
}
bool rio_app_feedback_scoped(uint32_t epoch, RioState state, const char *status, const char *transcript,
                             bool speaking) {
    if (!scoped(epoch) || unsigned(state) > RIO_OFFLINE || app_state.model.conversation_active || speaking ||
        state == RIO_LISTENING || state == RIO_SPEAKING || (transcript && *transcript))
        return false;
    feedback_impl(state, status, transcript, false);
    return true;
}
bool rio_app_set_conversation_active(uint32_t epoch, bool active) {
    if (!scoped(epoch))
        return false;
    if (active)
        return begin_conversation();
    if (!app_state.model.conversation_active)
        return false;
    end_conversation();
    update_background_state();
    return true;
}
uint32_t rio_app_conversation_id(void) {
    return app_state.model.conversation_active ? app_state.chat.conversation_id : 0;
}
bool rio_app_end_conversation_scoped(uint32_t epoch, uint32_t id) {
    if (!scoped(epoch) || !app_state.model.conversation_active || !id || id != app_state.chat.conversation_id)
        return false;
    end_conversation();
    update_background_state();
    return true;
}
bool rio_app_conversation_feedback(uint32_t epoch, uint32_t id, RioState state, const char *status,
                                   const char *transcript, bool speaking) {
    if (!scoped(epoch) || !app_state.model.conversation_active || !id ||
        id != app_state.chat.conversation_id || unsigned(state) > RIO_OFFLINE)
        return false;
    feedback_impl(state, status, transcript, speaking);
    // The voice worker supplies a verified reply on terminal success or on
    // playback failure after a verified plan. Do not lose it when the speech
    // overlay closes; the existing chat is the readable, scoped history.
    if (state == RIO_IDLE && !speaking && !app_state.chat.voice_reply_recorded) {
        if (transcript && *transcript) {
            append_chat(RIO_CHAT_RIO, transcript);
            app_state.chat.voice_reply_recorded = true;
        } else if (status && !std::strncmp(status, "Plan outcome unconfirmed", 24)) {
            append_chat(RIO_CHAT_NOTICE, status);
            app_state.chat.voice_reply_recorded = true;
        }
    }
    return true;
}
void rio_app_feedback(RioState state, const char *status, const char *transcript, bool speaking) {
    if (app_state.model.demo && unsigned(state) <= RIO_OFFLINE)
        feedback_impl(state, status, transcript, speaking);
}
void rio_app_set_chat_draft(const char *text) {
    char clean[sizeof app_state.model.chat_draft]{};
    auto result = rio_chat_text::copy(clean, sizeof clean, text ? text : "");
    if (result == rio_chat_text::Copy::Invalid) {
        app_state.chat.chat_draft_invalid = true;
        strcopy(app_state.model.chat_status, "Invalid UTF-8 or control character");
        app_state.view.dirty = true;
        return;
    }
    std::memcpy(app_state.model.chat_draft, clean, sizeof app_state.model.chat_draft);
    app_state.chat.chat_draft_invalid = result == rio_chat_text::Copy::Truncated;
    if (app_state.chat.chat_draft_invalid)
        strcopy(app_state.model.chat_status, "Message limit: 512 bytes");
    else if (!app_state.model.chat_busy)
        strcopy(app_state.model.chat_status, "");
    app_state.view.dirty = true;
}
bool rio_app_profile(const char *wire) {
    if (!wire || !app_state.connection.hook || app_state.model.demo || !app_state.model.online ||
        app_state.model.chat_busy || std::strlen(wire) > 512)
        return false;
    app_state.model.profile_action_request_id = app_state.model.profile_action_origin_epoch = 0;
    const auto kind = schedule_kind(wire);
    if (kind) {
        const size_t length = std::strlen(wire);
        if (length >= sizeof app_state.connection.schedule_retries[0].wire)
            return false;
        const uint64_t fingerprint = schedule_fingerprint(wire);
        ScheduleRetry *match = nullptr, *free = nullptr;
        for (auto &row : app_state.connection.schedule_retries) {
            if (row.id && row.kind == kind && row.length == length && row.fingerprint == fingerprint &&
                (!row.wire[0] || !std::strcmp(row.wire, wire)))
                match = &row;
            else if (!row.id && !free)
                free = &row;
        }
        if (!match) {
            if (!free || app_state.connection.next_schedule_id == UINT32_MAX) {
                strcopy(app_state.model.chat_status, "Check earlier reminder saves");
                app_state.view.dirty = true;
                return false;
            }
            match = free;
            match->id = ++app_state.connection.next_schedule_id;
            match->origin = app_state.model.service_epoch;
            match->kind = kind;
            match->length = uint16_t(length);
            match->fingerprint = fingerprint;
        }
        strcopy(match->wire, wire);
        app_state.model.profile_action_request_id = match->id;
        app_state.model.profile_action_origin_epoch = match->origin;
    }
    app_state.model.profile_busy = app_state.model.chat_busy = true;
    app_state.model.chat_turn = 0;
    strcopy(app_state.model.chat_outgoing, wire);
    strcopy(app_state.model.chat_status, "Saving");
    request(RIO_ACT_CHAT_SEND, 1);
    std::memset(app_state.model.chat_outgoing, 0, sizeof app_state.model.chat_outgoing);
    app_state.view.dirty = true;
    return true;
}
bool rio_app_chat_send(void) { return chat_send_impl(); }
bool rio_app_chat_started_scoped(uint32_t epoch, uint32_t *turn) {
    if (!scoped(epoch) || !turn || !app_state.model.chat_busy || app_state.model.chat_turn)
        return false;
    if (app_state.chat.next_chat_turn == UINT32_MAX)
        return false;
    app_state.model.chat_turn = ++app_state.chat.next_chat_turn;
    *turn = app_state.model.chat_turn;
    app_state.view.dirty = true;
    return true;
}
bool rio_app_chat_reply_scoped(uint32_t epoch, uint32_t turn, bool ok, const char *text, const char *status) {
    if (!scoped(epoch) || !turn || turn != app_state.model.chat_turn)
        return false;
    return finish_chat(ok, text, status);
}
bool rio_app_chat_abort_scoped(uint32_t epoch, const char *status) {
    if (!scoped(epoch) || !app_state.model.chat_busy)
        return false;
    app_state.model.profile_action_request_id = app_state.model.profile_action_origin_epoch = 0;
    app_state.model.chat_busy = app_state.model.profile_busy = false;
    app_state.model.chat_turn = 0;
    std::memset(app_state.model.chat_outgoing, 0, sizeof app_state.model.chat_outgoing);
    append_chat(RIO_CHAT_NOTICE, status && *status ? status : "Model unavailable");
    strcopy(app_state.model.chat_status, status && *status ? status : "Model unavailable");
    app_state.model.state = app_state.model.online || app_state.model.demo ? RIO_IDLE : RIO_OFFLINE;
    update_background_state();
    app_state.view.dirty = true;
    return true;
}
}
