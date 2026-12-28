// AllTest uses the real current desktop app, LVGL pointer/crown events and an
// isolated authenticated gateway. Backend checks execute in a separate process.
// All unavailable devices/models are reported as SKIPPED, never assumed passed.
json test_rows=json::array();
uint64_t test_task=0;
bool alltest_local_done=false;
void record_test(const std::string&name,bool pass,const std::string&details=""){test_rows.push_back({{"test",name},{"status",pass?"pass":"fail"},{"details",details}});}
void skip_test(const std::string&name,const std::string&details){test_rows.push_back({{"test",name},{"status","skipped"},{"details",details}});}
void app_advance(unsigned ms){rio_host::advance(ms,tick);rio_host::refresh();}
void physical_tap(int x,int y,unsigned hold=60){
 // Map the real desktop pointer position back through the same native input helper.
 int dx=int(std::lround(ui_x+(watchX+x)*ui_scale)),dy=int(std::lround(ui_y+(watchY+y)*ui_scale));
 touch(dx,dy,true);app_advance(hold);touch(dx,dy,false);app_advance(140);
}
void check_page(const char*name,RioPage p){record_test(name,rio_app_model()->page==p,"Actual LVGL page="+std::to_string(rio_app_model()->page));}
void app_nav_test(){
 auto root=smoke_dir/L"screens";fs::create_directories(root);
 auto restore=rio_app_get_daily_settings();rio_app_dispatch(RIO_ACT_HOME,0,nullptr);app_advance(100);
 physical_tap(148,388);check_page("Touch: home to task list",RIO_TASKS);
 rio_app_dispatch(RIO_ACT_HOME,0,nullptr);app_advance(100);physical_tap(316,388);check_page("Touch: home to application launcher",RIO_APPS);
 // Real crown system explores every installed screen, not screenshots.
 const char* names[]={"Clock","Weather","Calendar","Alarm","Timer","Stopwatch","Music","Agent settings","Battery","World clock","Notifications","Level","Noise","Camera","About","Calculator","Flashlight","Controls","Health","Files","Workout","Health history","Mini apps","Phone","Local music","Connectors","Skills","Automations"};
 for(int i=0;i<rio_launcher::count;i++){
  auto app=rio_launcher::order[i];rio_app_dispatch(RIO_ACT_APPS,0,nullptr);app_advance(80);auto before=rio_host::flush_count();
  // A hardware-style burst represents exactly i+1 crown detents.
  rio_app_input_crown_turn(i+1);app_advance(70);bool selected=rio_app_model()->app_focus==app;
  rio_app_input_crown_click();app_advance(170);
  auto page=app==RIO_APP_FILES?RIO_DOCUMENTS:app==RIO_APP_MINI_APPS?RIO_MINI_APPS:app==RIO_APP_MUSIC?RIO_MUSIC:app==RIO_APP_SETTINGS?RIO_AGENT_SETTINGS:RIO_APP_DETAIL;
  bool correct=selected&&rio_app_model()->page==page&&(app==RIO_APP_SETTINGS||rio_app_model()->app==app)&&rio_host::flush_count()>before;
  // Snapshot is from actual framebuffer; evidence is stored in isolated test only.
  std::string file="app-"+std::to_string(unsigned(app))+".png";bool snap=rio_host::snapshot((root/wide(file)).u8string());
  record_test(std::string("Crown / launch / render: ")+names[app],correct&&snap,"UI route + fresh frame; external service availability tested separately");
 }
 // Operation tests on reference skin. Fresh gestures rather than dispatching fake results.
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_CALCULATOR,nullptr);app_advance(120);
 physical_tap(146,192);physical_tap(204,192);physical_tap(319,359);physical_tap(146,247);physical_tap(263,359);
 record_test("Tap: calculator 78 + 4",std::string(rio_app_model()->calc.display)=="82",rio_app_model()->calc.display);
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_TIMER,nullptr);app_advance(120);physical_tap(323,416);bool timerSet=rio_app_model()->timer_seconds==360;physical_tap(233,416);app_advance(1100);bool timerRun=rio_app_model()->timer_seconds<360&&rio_app_model()->timer_running;physical_tap(233,416);record_test("Tap: timer add/start/pause",timerSet&&timerRun&&!rio_app_model()->timer_running,std::to_string(rio_app_model()->timer_seconds));
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_STOPWATCH,nullptr);app_advance(120);physical_tap(265,315);app_advance(1100);physical_tap(198,315);bool lap=rio_app_model()->stopwatch_lap_count==1;physical_tap(265,315);record_test("Tap: stopwatch start/lap/stop",lap&&!rio_app_model()->stopwatch_running);
 rio_app_dispatch(RIO_ACT_DETAIL,RIO_APP_ALARM,nullptr);app_advance(120);physical_tap(331,362);physical_tap(233,360);record_test("Tap: alarm adjust/enable",rio_app_model()->alarm_enabled,"actual local clock setting");
 rio_app_dispatch(RIO_ACT_HOME,0,nullptr);app_advance(150);
 physical_tap(233,180,700);record_test("Hold: mascot opens native UI",rio_app_model()->page!=RIO_HOME,"page="+std::to_string(rio_app_model()->page));
 rio_app_dispatch(RIO_ACT_APPS,0,nullptr);app_advance(150);auto a=rio_app_model()->app_focus;rio_host::swipe(120,207,335,207,220,tick);app_advance(150);record_test("Swipe: launcher stays functional",rio_app_model()->page==RIO_APPS,"Focus="+std::to_string(rio_app_model()->app_focus)+", previous="+std::to_string(a));
 rio_app_input_plus();app_advance(80);auto plus=rio_app_model()->app_focus;rio_app_input_minus();app_advance(80);record_test("Physical + / − controls",plus!=rio_app_model()->app_focus,"Launcher focus changed");
 rio_app_set_daily_settings(restore);
 auto old=cards;cards=ALL_CARDS^(1u<<DC_FILES)^(1u<<DC_LOG);save_cards();cards=0;load_cards();record_test("Desktop: persist and restore card selection",cards==(ALL_CARDS^(1u<<DC_FILES)^(1u<<DC_LOG)));cards=old;save_cards();
 // Real synthetic inputs (no physical sensor claims).
 exp_battery=42;exp_heart=92;last_sensor=0;app_advance(50);
 auto&s=rio_app_model()->local_sensors;record_test("Experiment: battery / HR routed to native model",(s.valid&RIO_SENSOR_BATTERY)&&(s.valid&RIO_SENSOR_HEART)&&s.battery_pct==42&&s.heart_bpm==92,"Synthetic test values");
 exp_battery=78;exp_heart=72;last_sensor=0;app_advance(50);
 rio_app_dispatch(RIO_ACT_HOME,0,nullptr);app_advance(150);
}
void run_backend_alltests(){
 auto python=appdir/L"python"/L"python.exe",script=appdir/L"software"/L"desktop"/L"alltest_backend.py",report=smoke_dir/L"backend.json";
 if(!fs::is_regular_file(script)){record_test("Backend regression runner",false,"Packaged runner missing");return;}
 std::wstring args=quoted(python)+L" -u "+quoted(script)+L" "+quoted(report);
 STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
 if(!CreateProcessW(python.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,appdir.c_str(),&si,&pi)){record_test("Backend regression runner",false,"Could not start process");return;}
 CloseHandle(pi.hThread);
 // Own child is bounded; parent UI is a separate process and remains responsive.
 if(WaitForSingleObject(pi.hProcess,180000)==WAIT_TIMEOUT){TerminateProcess(pi.hProcess,2);WaitForSingleObject(pi.hProcess,2000);record_test("Backend regression runner",false,"Timed out");}
 CloseHandle(pi.hProcess);
 try{std::ifstream f(report);json j;f>>j;for(auto&r:j.at("rows"))test_rows.push_back(r);}catch(...){record_test("Backend regression report",false,"Report missing or invalid");}
}
void write_alltest_report(){
 skip_test("Physical BLE / Wi-Fi watch", "No real watch connected to this isolated test");
 skip_test("Sensor calibration / GNSS / PPG", "Only explicitly synthetic inputs exercised");
 skip_test("Microphone and speaker capture", "Desktop talk gesture only; physical audio hardware not connected");
 skip_test("Internet relay", "Local TLS/SSH tests do not prove owner WAN deployment");
 skip_test("Paid external model provider", "Local Pi fixture and localhost SSE run without owner credentials");
 skip_test("External connectors / phone calls", "Requires owner account and authorized real device");
 skip_test("Windows signed mini-app install / full local filesystem", "Not ported to Windows yet; native route only");
 int pass=0,fail=0,skip=0;for(const auto&r:test_rows){auto s=r.value("status",std::string());if(s=="pass")++pass;else if(s=="fail")++fail;else ++skip;}
 json result={{"passed",pass},{"failed",fail},{"skipped",skip},{"scope","Actual Win32/LVGL + localhost gateway + Pi SDK fixture; not exhaustive physical testing"},{"rows",test_rows}};
 std::ofstream f(smoke_dir/L"alltest.json");f<<result.dump(2)<<"\n";
 std::ofstream text(smoke_dir/L"alltest.txt");text<<"RiOS ALLTEST\n"<<pass<<" passed / "<<fail<<" failed / "<<skip<<" skipped\n\n";for(const auto&r:test_rows)text<<r.value("status",std::string())<<"  "<<r.value("test",std::string())<<"  "<<r.value("details",std::string())<<"\n";
 exit_code=fail?1:0;alive=false;
}
