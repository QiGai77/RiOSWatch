// Included inside the chat view namespace. The settings keyboard never touches chat drafts.
constexpr const char* presets[3][4]={
 {"Personal assistant","Code reviewer","Study coach","Project lead"},
 {"Concise","Warm","Direct","Detailed"},
 {"stella","tide",nullptr,nullptr}
};
void close_panel(ChatView* h){
 if(!h->panel)return;
 if(h->field[2])lv_textarea_set_text(h->field[2],"");
 lv_obj_delete_async(h->panel);h->panel=nullptr;h->editor=nullptr;
 for(auto& f:h->field)f=nullptr;
}
void dismiss(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(!h->saving)close_panel(h);
}
void choose(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 for(int i=0;i<3;i++){
  if(lv_event_get_target(e)!=lv_obj_get_parent(h->choice[i]))continue;
  h->options[i]=(h->options[i]+1)%(i==2?2:4);
  lv_label_set_text(h->choice[i],presets[i][h->options[i]]);
 }
}
void field_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(!h->panel)return;
 auto* ta=static_cast<lv_obj_t*>(lv_event_get_target(e));
 lv_keyboard_set_textarea(h->editor,ta);
 lv_obj_set_y(h->panel,ta==h->field[2]?-95:0);
 lv_obj_set_y(h->editor,ta==h->field[2]?394:299);
 show(h->editor,true);
}
void keyboard_done(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(h->panel){lv_obj_set_y(h->panel,0);show(h->editor,false);}
}
void save_panel(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 if(h->saving)return;
 char wire[513]{};
 int n;
 if(h->style){
  n=snprintf(wire,sizeof wire,"style\n%s\n%s\n%s",presets[0][h->options[0]],presets[1][h->options[1]],presets[2][h->options[2]]);
 }else{
  auto base=lv_textarea_get_text(h->field[0]),model=lv_textarea_get_text(h->field[1]),key=lv_textarea_get_text(h->field[2]);
  if(!*base&&!*model&&!*key)n=snprintf(wire,sizeof wire,"reset");
  else if(!*base||!*model){lv_label_set_text(h->note,"Enter URL and model");return;}
  else n=snprintf(wire,sizeof wire,"model\n%s\n%s\n%s",base,model,key);
 }
 if(n<=0||n>512){lv_label_set_text(h->note,"Values too long");return;}
 h->saving=rio_app_profile(wire);
 std::memset(wire,0,sizeof wire);
 if(!h->style)lv_textarea_set_text(h->field[2],"");
 lv_label_set_text(h->note,h->saving?"Saving...":"Connect the gateway");
}
void open_panel(ChatView* h,bool style){
 const auto* m=rio_app_model();
 if(h->panel||m->chat_busy)return;
 keyboard_set(h,false);h->style=style;
 auto* panel=h->panel=box(h->root,0,0,466,466,0,0);
 lv_obj_set_style_bg_color(panel,col(0),0);lv_obj_set_style_bg_opa(panel,LV_OPA_COVER,0);
 lv_obj_add_flag(panel,LV_OBJ_FLAG_CLICKABLE);
 text(panel,m->time,160,20,146,&font20,0xE7E7EE,LV_TEXT_ALIGN_CENTER);
 auto* back=box(panel,78,63,42,42,0x272830,21);
 lv_obj_add_flag(back,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(back,dismiss,LV_EVENT_CLICKED,h);
 text(back,LV_SYMBOL_LEFT,0,11,42,&font16,0xF1F2F6,LV_TEXT_ALIGN_CENTER);
 text(panel,style?"Personalize RIO":"Model settings",123,48,220,&font20,0xF1F2F6,LV_TEXT_ALIGN_CENTER);
 h->note=text(panel,style?"Tap to change":"OpenAI-compatible",121,77,225,&font16,0xA8C7FA,LV_TEXT_ALIGN_CENTER);
 const char* labels[]={"Base URL","Model ID","API key"};
 const char* hints[]={"https://host/v1","Enter model name","Optional"};
 const char* names[]={"Persona","Tone","Voice"};
 for(int i=0;i<3;i++){
  auto* row=box(panel,69,110+i*79,328,70,0x18191D,28);
  text(row,style?names[i]:labels[i],18,8,286,&font14,0xB9BBC6);
  if(style){
   h->options[i]=0;
   for(unsigned j=0;j<4&&presets[i][j];j++)if(strstr(m->chat_style,presets[i][j]))h->options[i]=j;
   h->choice[i]=text(row,presets[i][h->options[i]],18,32,260,&font20,0xF1F2F6);
   text(row,LV_SYMBOL_RIGHT,285,25,30,&font16,0xA8C7FA);
   lv_obj_add_flag(row,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(row,choose,LV_EVENT_CLICKED,h);
  }else{
   auto* f=h->field[i]=lv_textarea_create(row);lv_obj_remove_style_all(f);lv_obj_set_pos(f,18,29);lv_obj_set_size(f,294,37);
   lv_obj_set_style_text_font(f,&font18,0);lv_obj_set_style_text_color(f,col(0xF1F2F6),0);
   lv_obj_set_style_text_color(f,col(0x9296A3),LV_PART_TEXTAREA_PLACEHOLDER);
   lv_textarea_set_one_line(f,true);lv_textarea_set_max_length(f,i==0?179:i==1?95:230);
   lv_textarea_set_placeholder_text(f,hints[i]);
   if(i==2){lv_textarea_set_password_mode(f,true);lv_textarea_set_password_show_time(f,0);}
   else lv_textarea_set_text(f,i?m->chat_model:m->chat_base);
   lv_obj_add_event_cb(f,field_event,LV_EVENT_CLICKED,h);
  }
 }
 auto* save=box(panel,121,354,224,56,0xA8C7FA,28);
 lv_obj_add_flag(save,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(save,save_panel,LV_EVENT_CLICKED,h);
 text(save,style?"Save preferences":"Save & connect",0,15,224,&font18,0x0B2036,LV_TEXT_ALIGN_CENTER);
 if(!style){
  h->editor=lv_keyboard_create(panel);lv_obj_set_size(h->editor,438,150);lv_obj_align(h->editor,LV_ALIGN_TOP_LEFT,14,299);
  lv_obj_set_style_bg_color(h->editor,col(0x1D1E23),0);
  lv_obj_set_style_text_font(h->editor,&font14,LV_PART_ITEMS);
  lv_obj_set_style_bg_color(h->editor,col(0x353740),LV_PART_ITEMS);
  lv_obj_set_style_text_color(h->editor,col(0xF3F4FA),LV_PART_ITEMS);
  lv_keyboard_set_map(h->editor,LV_KEYBOARD_MODE_TEXT_LOWER,lower_map,key_ctrl);
  lv_keyboard_set_map(h->editor,LV_KEYBOARD_MODE_TEXT_UPPER,upper_map,key_ctrl);
  lv_keyboard_set_map(h->editor,LV_KEYBOARD_MODE_SPECIAL,special_map,key_ctrl);
  lv_obj_add_event_cb(h->editor,keyboard_done,LV_EVENT_READY,h);
  lv_obj_add_event_cb(h->editor,[](lv_event_t* e){
   auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
   auto key=lv_keyboard_get_selected_button(h->editor);
   if(key==LV_BUTTONMATRIX_BUTTON_NONE)return;
   auto* name=lv_keyboard_get_button_text(h->editor,key);
   if(name&&(!strcmp(name,LV_SYMBOL_OK)||!strcmp(name,LV_SYMBOL_KEYBOARD)))keyboard_done(e);
  },LV_EVENT_VALUE_CHANGED,h);
  lv_obj_add_event_cb(h->editor,keyboard_done,LV_EVENT_CANCEL,h);
  show(h->editor,false);
 }
}
void profile_event(lv_event_t* e){open_panel(static_cast<ChatView*>(lv_event_get_user_data(e)),false);}
void style_event(lv_event_t* e){open_panel(static_cast<ChatView*>(lv_event_get_user_data(e)),true);}
void fold_event(lv_event_t* e){
 auto* h=static_cast<ChatView*>(lv_event_get_user_data(e));
 h->expanded=!h->expanded;show(h->details,h->expanded);
 lv_obj_set_height(h->pending,h->expanded?143:58);
 lv_label_set_text(h->chevron,h->expanded?LV_SYMBOL_UP:LV_SYMBOL_DOWN);
 lv_obj_update_layout(h->scroll);lv_obj_scroll_to_y(h->scroll,100000,LV_ANIM_OFF);
}
void pending_card(ChatView* h,const RioModel* m){
 h->expanded=false;
 auto* panel=h->pending=box(h->scroll,0,0,342,58,0x202126,21);
 lv_obj_add_flag(panel,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(panel,fold_event,LV_EVENT_CLICKED,h);
 auto* spinner=lv_spinner_create(panel);lv_obj_set_pos(spinner,18,16);lv_obj_set_size(spinner,26,26);
 lv_obj_set_style_arc_color(spinner,col(0x42434A),LV_PART_MAIN);
 lv_obj_set_style_arc_width(spinner,3,LV_PART_MAIN);lv_obj_set_style_arc_width(spinner,3,LV_PART_INDICATOR);
 lv_obj_set_style_arc_color(spinner,col(0xA8C7FA),LV_PART_INDICATOR);
 auto* msg=m->chat_outgoing;
 bool review=strstr(msg,"review")||strstr(msg,"Review")||strstr(msg,"审查")||strstr(msg,"评审");
 text(panel,review?"Reviewing Code...":"Thinking...",58,16,235,&font20,0xF1F2F6);
 h->chevron=text(panel,LV_SYMBOL_DOWN,302,20,32,&font16,0xB1CCFF);
 h->details=box(panel,18,58,306,75,0x202126,0);
 text(h->details,LV_SYMBOL_OK "   Request sent",4,0,290,&font16,0x9FE6B8);
 text(h->details,"Waiting for a reply",4,24,290,&font16,0xE8E7ED);
 text(h->details,"Tap X to cancel",4,48,290,&font14,0xB9BBC6);
 show(h->details,false);
}
