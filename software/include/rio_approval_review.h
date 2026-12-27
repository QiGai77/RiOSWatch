#pragma once
#include "rio_ui.h"

namespace rio_review {
// Rendering grants permission to interact with the exact currently displayed
// scope. An event may change the page or arm confirmation, but cannot make the
// next approval event eligible until that new page has actually been rendered.
// Proposal identity, expiry, authorization and task ownership remain in rio_app.
enum class Decision { Ignore, RenderConfirmation, Submit };
class Gate {
    bool readable_=false,next_=false,full_scope_=false,armed_=false;
public:
    void reset(){readable_=next_=full_scope_=armed_=false;}
    void begin_render(){readable_=next_=false;}
    void layout(bool readable,bool next){readable_=readable;next_=next&&!readable;}
    bool readable()const{return readable_;}
    bool next_ready()const{return next_;}
    bool full_scope()const{return full_scope_;}
    bool armed()const{return armed_;}
    bool open_scope(){
        if(!next_||full_scope_)return false;
        readable_=next_=armed_=false;full_scope_=true;return true;
    }
    Decision decide(RioAction action,bool risk){
        if(action==RIO_ACT_REJECT){begin_render();armed_=false;return Decision::Submit;}
        if(!readable_||(action!=RIO_ACT_APPROVE&&action!=RIO_ACT_APPROVE_CONFIRM))return Decision::Ignore;
        if(action==RIO_ACT_APPROVE_CONFIRM&&(!risk||!armed_))return Decision::Ignore;
        begin_render();
        if(risk&&action==RIO_ACT_APPROVE){armed_=true;return Decision::RenderConfirmation;}
        armed_=false;return Decision::Submit;
    }
};
}
