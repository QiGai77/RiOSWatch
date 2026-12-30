// Chat send and speech start/end intents. UI owner only.
// A real voice turn requires a live scoped connection; the demo never sends audio.
// Conversation identity is allocated before dispatch, and stale replies are fenced.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void event_conversation(RioModel &model, ConnectionState &connection, Event e) {
    switch (e.action) {
    case RIO_ACT_CHAT_SEND:
        chat_send_impl();
        break;
    case RIO_ACT_TALK_START:
        if (!model.demo && (!model.online || !connection.hook)) {
            local_status("Connect RIO gateway");
            break;
        }
        if (model.speech_active && model.state == RIO_LISTENING)
            break;
        if (model.conversation_active) {
            end_conversation();
            request(RIO_ACT_STOP, 0);
        }
        if (!begin_conversation())
            break;
        go(RIO_HOME);
        model.state = RIO_LISTENING;
        model.speech_active = true;
        local_status(model.demo ? "Demo listening - no recording" : "Listening");
        request(e.action, 0);
        break;
    case RIO_ACT_TALK_END:
        if (!model.speech_active || model.state != RIO_LISTENING)
            break;
        model.speech_active = false;
        if (model.demo) {
            end_conversation();
            local_status("Demo only - no voice sent");
        } else {
            model.state = RIO_THINKING;
            local_status("Processing");
            request(e.action, 0);
        }
        break;
    default:
        break;
    }
}
}
