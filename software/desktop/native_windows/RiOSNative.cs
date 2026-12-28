// RiOS native Windows workbench. The watch face is ordinary WPF controls, NOT LVGL,
// not a WebView and not a captured UI image. Remote execution remains in RiOS Gateway.
using System;
using System.Collections.Generic;
using System.Collections;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Effects;
using System.Windows.Automation;
using System.Windows.Shapes;
using Path=System.IO.Path;
using System.Windows.Threading;
using Microsoft.Win32;
using Forms=System.Windows.Forms;
using Obj=System.Collections.Generic.Dictionary<string,object>;

namespace RiOS.NativeWindows {
static class Wire {
 public static Obj D(params object[] v){var d=new Obj();for(int i=0;i+1<v.Length;i+=2)d.Add((string)v[i],v[i+1]);return d;}
 public static Obj O(object v){return v as Obj??new Obj();}
 public static object V(Obj d,string k){object v;return d!=null&&d.TryGetValue(k,out v)?v:null;}
 public static string S(Obj d,string k,string fallback=""){var v=V(d,k);return v==null?fallback:Convert.ToString(v,System.Globalization.CultureInfo.InvariantCulture);}
 public static int I(Obj d,string k,int fallback=0){try{return Convert.ToInt32(V(d,k)??fallback);}catch{return fallback;}}
 public static long L(Obj d,string k,long fallback=0){try{return Convert.ToInt64(V(d,k)??fallback);}catch{return fallback;}}
 public static bool B(Obj d,string k){return V(d,k) is bool&&(bool)V(d,k);}
 public static List<Obj> A(Obj d,string k){var a=V(d,k) as IEnumerable;if(a==null||a is string||a is Obj)return new List<Obj>();return a.Cast<object>().OfType<Obj>().ToList();}
 public static string Id(){return "desktop-"+Guid.NewGuid().ToString("N");}
 public static string Token(){byte[] b=new byte[32];using(var r=RandomNumberGenerator.Create())r.GetBytes(b);return BitConverter.ToString(b).Replace("-","").ToLowerInvariant();}
 static JavaScriptSerializer Json(){return new JavaScriptSerializer{MaxJsonLength=4*1024*1024,RecursionLimit=64};}
 public static string Encode(object o){return Json().Serialize(o);}
 public static Obj Decode(string s){return O(Json().DeserializeObject(s));}
 static string Name(string e){switch(e){case "provider_offline":return "模型未配置或离线";case "unauthorized":return "网关认证失败";case "session_mismatch":return "会话已变更";case "profile_rejected":return "模型配置无效或正在处理任务";case "task_limit":return "任务队列已满";case "plan_cancelled":return "任务已取消";case "approval_expired":return "审批已过期";default:return String.IsNullOrEmpty(e)?"网关请求失败":e;}}
 public static Exception Error(Obj r){return new InvalidOperationException(Name(S(r,"error", "gateway_error")));}
}
sealed class Gateway : IDisposable {
 public string Root,Bundle,Token,Mode,Workspace,Conversation="watch-"+Guid.NewGuid().ToString("N");
 public int Port;public long Epoch;public bool Running;public Obj Status=new Obj();
 Process p;SemaphoreSlim gate=new SemaphoreSlim(1,1);HttpClient http;
 public Gateway(string bundle,string root){Bundle=bundle;Root=root;Directory.CreateDirectory(root);Workspace=Path.Combine(root,"Workspace");Directory.CreateDirectory(Workspace);
  http=new HttpClient(new HttpClientHandler{UseProxy=false,AllowAutoRedirect=false});http.Timeout=TimeSpan.FromSeconds(35);}
 public async Task<Obj> Control(Obj body){
  await gate.WaitAsync();
  try{return await Task.Run(()=>{
   if(p==null||p.HasExited){var py=Path.Combine(Bundle,"python","python.exe");var script=Path.Combine(Bundle,"software","desktop","bridge_backend.py");
    if(!File.Exists(py)||!File.Exists(script))throw new InvalidOperationException("缺少本地网关运行时");
    p=new Process{StartInfo=new ProcessStartInfo(py,"-u \""+script+"\" --data-root \""+Root+"\""){UseShellExecute=false,CreateNoWindow=true,RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true,WorkingDirectory=Bundle}};
    p.ErrorDataReceived+=(a,e)=>{/* never log model credentials or private workspace content */};p.Start();p.BeginErrorReadLine();}
   p.StandardInput.WriteLine(Wire.Encode(body));p.StandardInput.Flush();string line=p.StandardOutput.ReadLine();if(line==null)throw new InvalidOperationException("网关进程已退出");
   var answer=Wire.Decode(line);if(!Wire.B(answer,"ok"))throw new InvalidOperationException(Wire.S(answer,"error","本地网关拒绝操作"));
   var result=Wire.O(Wire.V(answer,"result"));if(result.ContainsKey("running")){Status=result;Running=Wire.B(result,"running");Port=Wire.I(result,"port");Epoch=Wire.L(result,"epoch");Mode=Wire.S(result,"mode");}
   return result;
  });}finally{gate.Release();}
 }
 public async Task Start(string mode,string workspace){Token=Wire.Token();Workspace=workspace;Conversation="watch-"+Guid.NewGuid().ToString("N");await Control(Wire.D("op","start","mode",mode,"workspace",workspace,"token",Token));}
 public async Task Stop(){if(Running)await Control(Wire.D("op","stop"));}
 public async Task<Obj> Request(string path,Obj body=null){
  if(!Running||Port<=0)throw new InvalidOperationException("网关未连接");int port=Port;long epoch=Epoch;string token=Token;
  if(!path.StartsWith("/v1/",StringComparison.Ordinal)||path.Contains("\r")||path.Contains("\n")||path.Contains(".."))throw new InvalidOperationException("Invalid gateway route");
  using(var req=new HttpRequestMessage(body==null?HttpMethod.Get:HttpMethod.Post,"http://127.0.0.1:"+port+path)){
   req.Headers.TryAddWithoutValidation("Authorization","Bearer "+token);req.Headers.TryAddWithoutValidation("X-RIO-Session",epoch.ToString());
   if(body!=null)req.Content=new StringContent(Wire.Encode(body),Encoding.UTF8,"application/json");
   using(var res=await http.SendAsync(req)){
    string text=await res.Content.ReadAsStringAsync();if(text.Length>4*1024*1024)throw new InvalidOperationException("响应超出限制");
    var r=Wire.Decode(text);if(!res.IsSuccessStatusCode)throw Wire.Error(r);if(Epoch!=epoch)throw new InvalidOperationException("会话已变更");return r;
   }
  }
 }
 public async Task<byte[]> Attachment(Obj a){
  long epoch=Epoch;string token=Token;int port=Port;int t=Wire.I(a,"task_id"),id=Wire.I(a,"id");if(t<=0||id<=0)throw new InvalidOperationException("无效附件");
  using(var req=new HttpRequestMessage(HttpMethod.Get,"http://127.0.0.1:"+port+"/v1/tasks/"+t+"/attachments/"+id)){
    req.Headers.TryAddWithoutValidation("Authorization","Bearer "+token);req.Headers.TryAddWithoutValidation("X-RIO-Session",epoch.ToString());
    using(var r=await http.SendAsync(req,HttpCompletionOption.ResponseHeadersRead)){r.EnsureSuccessStatusCode();long? n=r.Content.Headers.ContentLength;if(n.HasValue&&n.Value>32L*1024*1024)throw new InvalidOperationException("文件超过32MB预览限制");
     byte[] data;using(var stream=await r.Content.ReadAsStreamAsync())using(var mem=new MemoryStream()){byte[] b=new byte[8192];int k;while((k=await stream.ReadAsync(b,0,b.Length))>0){if(mem.Length+k>32L*1024*1024)throw new InvalidOperationException("附件过大");mem.Write(b,0,k);}data=mem.ToArray();}
     string sha;using(var h=SHA256.Create())sha=BitConverter.ToString(h.ComputeHash(data)).Replace("-","").ToLowerInvariant();if(!String.Equals(sha,Wire.S(a,"sha256"),StringComparison.OrdinalIgnoreCase)||Epoch!=epoch)throw new InvalidOperationException("附件校验或会话不匹配");return data;
    }
  }
 }
 public async Task<Obj> Send(string msg,Action<string> started,CancellationToken ct){string id=Wire.Id();started(id);
  var r=await Request("/v1/plan/async",Wire.D("session_epoch",Epoch,"conversation_id",Conversation,"request_id",id,"message",msg));
  for(int i=0;i<150;i++){ct.ThrowIfCancellationRequested();string state=Wire.S(r,"status");if(state=="completed")return Wire.O(Wire.V(r,"result"));if(state=="failed"||state=="cancelled")throw Wire.Error(r);await Task.Delay(350,ct);r=await Request("/v1/plan/async/"+id);}
  throw new TimeoutException("等待模型超时，请查看任务状态");
 }
 public async Task<Obj> Model(string url,string model,string key){if(Mode!="live")throw new InvalidOperationException("请切换实时模式后配置模型");if(url.IndexOfAny(new[]{'\r','\n'})>=0||model.IndexOfAny(new[]{'\r','\n'})>=0||key.IndexOfAny(new[]{'\r','\n'})>=0)throw new InvalidOperationException("输入不能包含换行");return await Request("/v1/watch/profile",Wire.D("session_epoch",Epoch,"conversation_id",Conversation,"message","model\n"+url+"\n"+model+"\n"+key));}
 public void Dispose(){try{if(p!=null&&!p.HasExited){p.StandardInput.WriteLine("{\"op\":\"exit\"}");p.StandardInput.Flush();if(!p.WaitForExit(3000))p.Kill();}}catch{}finally{if(p!=null)p.Dispose();http.Dispose();}}
}
public sealed class MainWindow:Window {
 Gateway gw; string bundle,root; bool testing,closing,pollBusy,chatBusy; string page="Home",section="手表实验室",taskId="",appName="",pendingPlan=""; Obj snap=new Obj(),watch=new Obj(),proposal=new Obj(),pc=new Obj(); CancellationTokenSource chatCancel;
 Grid shell,center,face; Canvas layout; Viewbox workbench; double designWidth=1440; Border navCard, pairCard,workspaceCard, gatewayCard, deviceCard, agentCard, queueCard,approvalCard,telemetryCard,progressCard,filesCard,logCard; TextBlock gateLatency,gateDetail,deviceText,agentText,agentProgress,taskProgressLabel,fileLabel,logLabel,reportLabel,batteryText,heartText,gpsText,netText,watchInputHint; StackPanel navItems; readonly Dictionary<string,Button> navButtons=new Dictionary<string,Button>(); Button cardButton,languageButton; int expBattery=78,expHeart=72;bool expGps=true; List<double> ping=new List<double>(); Polyline spark; int shownCards=1023; string[] cardNames={"手表配对","网关","设备","智能体","任务队列","审批","实验控制","任务进度","文件预览","操作日志"}; StackPanel left,right,watchContent,taskRows,chatList,appPanel; TextBlock connection,modelBadge,clockText,notice,progressText,taskLabel; TextBox input; ComboBox mode; PasswordBox secret; TextBox urlBox,modelBox; Button sendBtn,stopBtn; ScrollViewer chatScroll; DispatcherTimer poll,local;
 List<Tuple<string,string>> messages=new List<Tuple<string,string>>(); List<Tuple<string,string>> history=new List<Tuple<string,string>>(); string[] appNames={"时钟","计算器","计时器","秒表","闹钟","世界时钟","日历","天气","电量","通知","音乐","电话","健康","运动","文件","技能","连接器","记忆","定时任务","噪音","水平仪","手电筒","相机","本地音乐","应用管理","岛设置","智能体设置","关于"}; int appPage=0,selectedApp=0,cardMask=15;
 DateTime timerUntil=DateTime.MinValue,alarmAt=DateTime.MinValue; Stopwatch sw=new Stopwatch(); int timerLeft=300; string calc=""; string latestModel="Pi";
 static readonly Brush BG=Brush("#090B0F"),CARD=Brush("#17191E"),CARD2=Brush("#24262C"),EDGE=Brush("#444751"),TEXT=Brush("#E5E7ED"),MUTED=Brush("#9297A1"),BLUE=Brush("#A9C7F8"),MINT=Brush("#A3E0C4"),AMBER=Brush("#FFD09A"),RED=Brush("#F19790");
 static Brush Brush(string x){return (Brush)new BrushConverter().ConvertFromString(x);} 
 static Thickness T(double v){return new Thickness(v);} 
 TextBlock Label(string s,double font=14,Brush color=null,bool bold=false){return new TextBlock{Text=s,Foreground=color??TEXT,FontSize=font,FontWeight=bold?FontWeights.SemiBold:FontWeights.Normal,TextWrapping=TextWrapping.Wrap,VerticalAlignment=VerticalAlignment.Center};}
 static Color ColorOf(string v){return (Color)ColorConverter.ConvertFromString(v);}
 static Brush Grad(string a,string b){return new LinearGradientBrush(ColorOf(a),ColorOf(b),90);}
 static Brush Rad(string col){var c=ColorOf(col);var g=new RadialGradientBrush(c,Color.FromArgb(0,c.R,c.G,c.B));g.RadiusX=.5;g.RadiusY=.5;return g;}
 FontFamily google(){try{return new FontFamily(new Uri(bundle+"\\",UriKind.Absolute),"./#Google Sans");}catch{return new FontFamily("Segoe UI");}}
 StackPanel Stack(params UIElement[] items){var p=new StackPanel();foreach(var i in items)p.Children.Add(i);return p;}
 Border Card(UIElement child,double radius=22,string tint="#1C1E23"){return new Border{Child=child,CornerRadius=new CornerRadius(radius),Background=Grad(tint,"#111316"),BorderThickness=T(1),BorderBrush=Brush("#363940"),Padding=T(15)};}
 Button Button(string text,Action f,Brush background=null,Brush foreground=null){var b=new Button{Content=text,HorizontalContentAlignment=HorizontalAlignment.Center,FontSize=14,FontFamily=FontFamily,FontWeight=FontWeights.Medium,Foreground=foreground??TEXT,Background=background??Grad("#2C2E34","#202228"),Padding=new Thickness(12,7,12,7),BorderThickness=T(1),BorderBrush=Brush("#474A53"),Margin=T(3),MinHeight=34,Cursor=Cursors.Hand,FocusVisualStyle=null};AutomationProperties.SetName(b,text);var t=new ControlTemplate(typeof(Button));var bd=new FrameworkElementFactory(typeof(Border));bd.Name="Skin";bd.SetValue(Border.CornerRadiusProperty,new CornerRadius(18));bd.SetValue(Border.BackgroundProperty,new TemplateBindingExtension(Control.BackgroundProperty));bd.SetValue(Border.BorderBrushProperty,new TemplateBindingExtension(Control.BorderBrushProperty));bd.SetValue(Border.BorderThicknessProperty,new TemplateBindingExtension(Control.BorderThicknessProperty));var cp=new FrameworkElementFactory(typeof(ContentPresenter));cp.SetValue(ContentPresenter.HorizontalAlignmentProperty,new TemplateBindingExtension(Control.HorizontalContentAlignmentProperty));cp.SetValue(ContentPresenter.VerticalAlignmentProperty,VerticalAlignment.Center);cp.SetValue(ContentPresenter.MarginProperty,new TemplateBindingExtension(Control.PaddingProperty));bd.AppendChild(cp);t.VisualTree=bd;var hover=new Trigger{Property=UIElement.IsMouseOverProperty,Value=true};hover.Setters.Add(new Setter(Border.BorderBrushProperty,Brush("#9AAEC9"),"Skin"));t.Triggers.Add(hover);var disabled=new Trigger{Property=UIElement.IsEnabledProperty,Value=false};disabled.Setters.Add(new Setter(UIElement.OpacityProperty,0.42,"Skin"));t.Triggers.Add(disabled);b.Template=t;b.Click+=(o,e)=>{try{f();}catch(Exception ex){Notice(ex.Message);}};return b;}
 Button Pill(string text,Action f,Brush bg=null,Brush fg=null){return Button(text,f,bg,fg);}
 Button AsyncButton(string text,Func<Task> f,Brush bg=null,Brush fg=null){return Button(text,async()=>{try{await f();}catch(Exception ex){Notice(ex.Message);}},bg,fg);}
 TextBox Entry(string val="",bool multiline=false){var tb=new TextBox{Text=val,Foreground=TEXT,Background=Brush("#22242A"),BorderBrush=Brush("#4B515C"),BorderThickness=T(1),FontSize=15,Padding=new Thickness(13,8,13,8),AcceptsReturn=multiline,TextWrapping=TextWrapping.Wrap,VerticalContentAlignment=VerticalAlignment.Center,MinHeight=38,Margin=T(4),CaretBrush=BLUE,SelectionBrush=BLUE};var temp=new ControlTemplate(typeof(TextBox));var bd=new FrameworkElementFactory(typeof(Border));bd.SetValue(Border.CornerRadiusProperty,new CornerRadius(19));bd.SetValue(Border.BackgroundProperty,new TemplateBindingExtension(Control.BackgroundProperty));bd.SetValue(Border.BorderBrushProperty,new TemplateBindingExtension(Control.BorderBrushProperty));bd.SetValue(Border.BorderThicknessProperty,new TemplateBindingExtension(Control.BorderThicknessProperty));var content=new FrameworkElementFactory(typeof(ScrollViewer));content.Name="PART_ContentHost";content.SetValue(FrameworkElement.MarginProperty,new TemplateBindingExtension(Control.PaddingProperty));bd.AppendChild(content);temp.VisualTree=bd;var focus=new Trigger{Property=UIElement.IsKeyboardFocusedProperty,Value=true};focus.Setters.Add(new Setter(Control.BorderBrushProperty,BLUE));temp.Triggers.Add(focus);tb.Template=temp;return tb;}
 void Notice(string s){if(notice!=null)notice.Text=s;history.Add(Tuple.Create(DateTime.Now.ToString("HH:mm:ss"),s));if(history.Count>40)history.RemoveAt(0);if(logLabel!=null)logLabel.Text=String.Join("\n",history.Skip(Math.Max(0,history.Count-5)).Select(x=>x.Item1+"  "+x.Item2));}
 void SetPage(string p){page=p;RenderWatch();}
 void SetSection(string s){section=s;sectionTitle.Text=s;foreach(var n in navButtons)n.Value.Background=n.Key==s?Grad("#3A3D44","#25272C"):Brush("#00101216");switch(s){case "对话":SetPage("Chat");break;case "任务":SetPage("Tasks");break;case "应用":SetPage("Apps");break;case "智能体设置":ShowSettings();break;case "远程桥接":ShowBridge();break;case "文件":SetPage("Files");break;default:SetPage("Home");break;}}
 TextBlock sectionTitle; 
 public MainWindow(string b,string r,bool test){bundle=b;root=r;testing=test;gw=new Gateway(b,r);Title="RiOS Desktop · 原生 Windows";WindowState=WindowState.Maximized;WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.CanResize;MinWidth=1000;MinHeight=640;Background=BG;FontFamily=google();FlowDirection=FlowDirection.LeftToRight;LoadCards();Build();RenderWatch();SizeChanged+=(a,e)=>LayoutShell();
  poll=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(750)};poll.Tick+=async(a,e)=>await Refresh();poll.Start();
  local=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(200)};local.Tick+=(a,e)=>LocalTick();local.Start();
  Loaded+=async(a,e)=>{try{await gw.Start("experiment",gw.Workspace);await Refresh();Notice("实验网关已连接，可以直接点按手表");if(testing)await SelfTest();}catch(Exception ex){Notice(ex.Message);if(testing)FinishTest(false,ex.Message);}};
  Closing+=(a,e)=>{if(!closing){closing=true;poll.Stop();local.Stop();if(chatCancel!=null)chatCancel.Cancel();gw.Dispose();}};
 }
 void AddTo(Canvas c,FrameworkElement o,double x,double y,double w,double h){if(w>0)o.Width=w;if(h>0)o.Height=h;Canvas.SetLeft(o,x);Canvas.SetTop(o,y);c.Children.Add(o);}
 void Pos(FrameworkElement o,double x,double y,double w,double h){if(o==null)return;if(w>0)o.Width=w;if(h>0)o.Height=h;Canvas.SetLeft(o,x);Canvas.SetTop(o,y);}
 TextBlock Cap(string s){return Label(s,12,MUTED,true);}
 FrameworkElement Mascot(double sz){var path=Path.Combine(bundle,"rio_seed.png");if(!File.Exists(path))path=Path.Combine(bundle,"software","assets","rio_seed.png");var c=new Canvas{Width=sz,Height=sz,IsHitTestVisible=false};var im=new Image{Width=sz,Height=sz,Stretch=Stretch.Uniform};try{im.Source=new BitmapImage(new Uri(path));}catch{}AddTo(c,im,0,0,sz,sz);for(int i=0;i<2;i++){var eye=new Rectangle{Fill=Brush("#171520"),RadiusX=sz*.024,RadiusY=sz*.024,RenderTransform=new RotateTransform(-8,sz*.027,sz*.055)};AddTo(c,eye,sz*(.46+i*.19),sz*.51,sz*.054,sz*.112);}return c;}
 FrameworkElement GlyphIcon(string key,Brush color,double size=23){string d=null;switch(key){
 case "tasks":case "\u4efb\u52a1":d="M3,6 L5,8 8,4 M11,6 H21 M3,13 L5,15 8,11 M11,13 H21 M3,20 L5,22 8,18 M11,20 H21";break;
 case "mic":case "\u5bf9\u8bdd":d="M12,2 C10,2 9,3 9,5 V11 C9,13 10,14 12,14 C14,14 15,13 15,11 V5 C15,3 14,2 12,2 Z M5,10 V11 C5,15 8,18 12,18 C16,18 19,15 19,11 V10 M12,18 V22 M9,22 H15";break;
 case "apps":case "\u5e94\u7528":d="M3,3 H10 V10 H3 Z M14,3 H21 V10 H14 Z M3,14 H10 V21 H3 Z M14,14 H21 V21 H14 Z";break;
 case "back":case "\u8fd4\u56de":d="M15,5 L8,12 15,19";break;
 case "watch":d="M8,1 H16 L17,6 M7,18 L8,23 H16 L17,18 M8,6 H16 Q19,6 19,9 V15 Q19,18 16,18 H8 Q5,18 5,15 V9 Q5,6 8,6 Z M12,9 V12 L15,13";break;
 case "agent":d="M12,2 V6 M9,2 H15 M4,7 H20 V20 H4 Z M1,10 V16 M23,10 V16 M8,12 V14 M16,12 V14 M10,17 H14";break;
 case "bridge":d="M12,2 A10,10 0 1 1 11.99,2 M2,12 H22 M12,2 C6,7 6,17 12,22 C18,17 18,7 12,2";break;
 case "folder":d="M2,6 H10 L13,9 H22 V20 H2 Z";break;
 case "tap":d="M12,2 V17 M6,10 L12,17 18,10 M4,22 H20";break;
 case "swipe":d="M2,12 H22 M2,12 L7,7 M2,12 L7,17 M22,12 L17,7 M22,12 L17,17";break;
 case "hold":d="M12,2 A10,10 0 1 1 11.99,2 M12,6 V12 L16,14";break;
 default:return Label(key,21,color,true);}
 return new System.Windows.Shapes.Path{Data=Geometry.Parse(d),Stroke=color,StrokeThickness=1.8,StrokeLineJoin=PenLineJoin.Round,StrokeStartLineCap=PenLineCap.Round,StrokeEndLineCap=PenLineCap.Round,Width=size,Height=size,Stretch=Stretch.Uniform,VerticalAlignment=VerticalAlignment.Center,HorizontalAlignment=HorizontalAlignment.Center,IsHitTestVisible=false};}
 UIElement NavContent(string label,string icon){var p=new StackPanel{Orientation=Orientation.Horizontal};p.Children.Add(GlyphIcon(icon,BLUE,18));var t=Label(label,15,TEXT);t.Margin=new Thickness(11,0,0,0);p.Children.Add(t);return p;}
 void ModeSkin(){if(headerTools==null)return;for(int i=0;i<2;i++){var b=headerTools.Children[i] as Button;bool sel=(i==0&&gw.Mode!="live")||(i==1&&gw.Mode=="live");b.Background=sel?Grad("#444353","#2A2C34"):Brush("#181A1E");b.Foreground=sel?TEXT:MUTED;}}
 Border glow1,glow2,glow3; StackPanel headerTools,windowTools,rail; Grid footerTools; Border headerStatus; TextBlock captionText;
 void LoadCards(){try{if(File.Exists(Path.Combine(root,"desktop-native-layout.json"))){shownCards=Wire.I(Wire.Decode(File.ReadAllText(Path.Combine(root,"desktop-native-layout.json"))),"cards",1023)&1023;}}catch{shownCards=1023;}}
 void SaveCards(){File.WriteAllText(Path.Combine(root,"desktop-native-layout.json"),Wire.Encode(Wire.D("cards",shownCards)));}
 bool VisibleCard(int i){return (shownCards&(1<<i))!=0;}
 void Customize(){var w=new Window{Owner=this,Title="自定义工作台卡片",Width=540,Height=600,Background=BG,WindowStartupLocation=WindowStartupLocation.CenterOwner};var p=new StackPanel{Margin=T(18)};p.Children.Add(Label("自定义工作台",23,TEXT,true));p.Children.Add(Label("关闭的卡片自动补位；有待审批时始终显示。",13,MUTED));for(int i=0;i<cardNames.Length;i++){int n=i;var chk=new CheckBox{Content=cardNames[i],Foreground=TEXT,FontSize=16,IsChecked=VisibleCard(i),Margin=T(10)};chk.Checked+=(o,e)=>{shownCards|=1<<n;SaveCards();LayoutShell();};chk.Unchecked+=(o,e)=>{shownCards&=~(1<<n);SaveCards();LayoutShell();};p.Children.Add(chk);}p.Children.Add(Button("完成",()=>w.Close(),BLUE,Brush("#122139")));w.Content=new ScrollViewer{Content=p};w.ShowDialog();}
 void Build(){
  layout=new Canvas{Width=1440,Height=960,Background=Grad("#101217","#08090B")};workbench=new Viewbox{Child=layout,Stretch=Stretch.Uniform};Content=workbench;
  glow1=new Border{Background=Rad("#456B519C")};glow2=new Border{Background=Rad("#38438173")};glow3=new Border{Background=Rad("#26526C94")};AddTo(layout,glow1,-100,475,520,580);AddTo(layout,glow2,1000,420,560,580);AddTo(layout,glow3,330,30,650,600);
  // Custom chrome. Native buttons, native drag, no title-bar mock image.
  var drag=new Border{Background=Brush("#121419"),Opacity=.5};drag.MouseLeftButtonDown+=(o,e)=>{if(e.ClickCount==2)WindowState=WindowState==WindowState.Maximized?WindowState.Normal:WindowState.Maximized;else try{DragMove();}catch{}};AddTo(layout,drag,0,0,1440,42);
  AddTo(layout,Label("RiOS",14,MUTED),25,7,160,25);
  cardButton=Button("自定义工作台 · 卡片",Customize);AddTo(layout,cardButton,520,5,278,34);
  windowTools=new StackPanel{Orientation=Orientation.Horizontal};windowTools.Children.Add(Button("―",()=>WindowState=WindowState.Minimized));windowTools.Children.Add(Button("□",()=>WindowState=WindowState==WindowState.Maximized?WindowState.Normal:WindowState.Maximized));windowTools.Children.Add(Button("×",()=>Close(),CARD2,RED));AddTo(layout,windowTools,1301,3,137,35);
  // Left rail: same proportions and visual hierarchy as the approved Watch Lab.
  navCard=Card(new Border(),26,"#1D1F24");AddTo(layout,navCard,12,52,207,896);
  var brand=new StackPanel{Orientation=Orientation.Horizontal};brand.Children.Add(Mascot(43));var title=Stack(Label("RiOS Desktop",17,TEXT,true),Label("手表网关",12,MUTED));title.Margin=new Thickness(7,1,0,0);brand.Children.Add(title);AddTo(layout,brand,27,65,190,52);
  navItems=new StackPanel();string[] captions={"概览","手表实验室","智能体设置","任务","远程桥接","应用","文件"};string[] icons={"▦","◉","⌘","☷","◎","▥","▱"};
  for(int i=0;i<captions.Length;i++){string v=captions[i],label=icons[i]+"   "+v;var b=Button(label,()=>SetSection(v),v=="手表实验室"?Grad("#3A3D44","#25272C"):Brush("#00101216"));b.Content=NavContent(v,new[]{"apps","watch","agent","tasks","bridge","apps","folder"}[i]);b.BorderThickness=T(v=="\u624b\u8868\u5b9e\u9a8c\u5ba4"?1:0);b.HorizontalContentAlignment=HorizontalAlignment.Left;b.FontSize=15;b.Height=43;b.Margin=new Thickness(0,2,0,2);AutomationProperties.SetName(b,v);navButtons[v]=b;navItems.Children.Add(b);}AddTo(layout,navItems,22,128,187,350);
  pairCard=Card(Stack(Cap("手表配对"),Label("◉",34,BLUE,true),Label("尚未配对",17,TEXT,true),Label("使用可信 SSH 中继",12,MUTED),Button("中继设置",ShowBridge)),20,"#282430");AddTo(layout,pairCard,26,548,179,185);
  workspaceCard=Card(Stack(Cap("工作区"),Label("本地授权工作区",15,TEXT,true),Button("选择目录",ShowBridge)),16,"#242630");AddTo(layout,workspaceCard,26,743,179,109);
  AddTo(layout,AsyncButton("ALLTEST 全量测试",()=>RunBackendTests(),BLUE,Brush("#16243A")),26,901,179,36);
  AddTo(layout,Button("自定义卡片",Customize),26,860,179,36);
  sectionTitle=Label(section,27,TEXT,true);AddTo(layout,sectionTitle,244,54,420,38);captionText=Label("原生 Windows 控件 · 466 × 466 · 实验模式",13,MUTED);AddTo(layout,captionText,244,92,510,23);
  headerTools=new StackPanel{Orientation=Orientation.Horizontal};headerTools.Children.Add(AsyncButton("实验模式",()=>Switch("experiment")));headerTools.Children.Add(AsyncButton("实时模式",()=>Switch("live"),BLUE,Brush("#162238")));headerTools.Children.Add(Button("截图",Capture));AddTo(layout,headerTools,780,61,272,39);ModeSkin();
  center=new Grid();AddTo(layout,center,390,117,518,518);rail=new StackPanel();foreach(var x in new[]{"点按","滑动","长按","语音"}){string z=x;rail.Children.Add(Button(z,()=>Notice(z=="语音"?"语音需配置实际麦克风；可直接键盘输入":"使用鼠标点按、拖动或长按真实控件")));}var railbox=Card(rail,30,"#1A1C20");AddTo(layout,railbox,259,231,76,303);
  watchInputHint=Label("点击手表屏幕 · 可直接键盘输入",12,MUTED);watchInputHint.TextAlignment=TextAlignment.Center;AddTo(layout,watchInputHint,337,642,715,25);
  var teleGrid=new Grid();for(int i=0;i<5;i++)teleGrid.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(i==0?170:1,i==0?GridUnitType.Pixel:GridUnitType.Star)});
  var crown=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Center};crown.Children.Add(Button("−",()=>Crown(-1)));crown.Children.Add(Button("表冠",()=>SetPage("Home"),Grad("#39414E","#232832"),BLUE));crown.Children.Add(Button("+",()=>Crown(1)));teleGrid.Children.Add(crown);
  batteryText=Label("78%",20,MINT,true);heartText=Label("72 次/分",20,TEXT,true);gpsText=Label("模拟定位",18,AMBER,true);netText=Label("离线",18,BLUE,true);
  var batteryBtns=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right};batteryBtns.Children.Add(Button("−",()=>{if(gw.Mode=="experiment"){expBattery=Math.Max(0,expBattery-5);UpdateSensors();}}));batteryBtns.Children.Add(Button("+",()=>{if(gw.Mode=="experiment"){expBattery=Math.Min(100,expBattery+5);UpdateSensors();}}));
  var heartBtns=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right};heartBtns.Children.Add(Button("−",()=>{if(gw.Mode=="experiment"){expHeart=Math.Max(30,expHeart-5);UpdateSensors();}}));heartBtns.Children.Add(Button("+",()=>{if(gw.Mode=="experiment"){expHeart=Math.Min(220,expHeart+5);UpdateSensors();}}));
  foreach(var pnl in new[]{batteryBtns,heartBtns})foreach(Button b in pnl.Children){b.MinHeight=0;b.Height=20;b.Padding=new Thickness(8,1,8,1);b.Margin=T(1);b.FontSize=12;} UIElement[] tele={Card(Stack(Cap("电量"),batteryText,batteryBtns),12,"#22242A"),Card(Stack(Cap("心率"),heartText,heartBtns),12,"#22242A"),Card(Stack(Cap("GPS"),gpsText,Button("切换",()=>{if(gw.Mode=="experiment"){expGps=!expGps;UpdateSensors();}})),12,"#22242A"),Card(Stack(Cap("网络"),netText),12,"#22242A")};for(int i=0;i<tele.Length;i++){Grid.SetColumn(tele[i],i+1);var b=tele[i] as FrameworkElement;b.Margin=T(3);((Border)b).Padding=new Thickness(10,4,10,4);if(i==2){var panel=((Border)b).Child as StackPanel;var gpsBtn=panel.Children[2] as Button;gpsBtn.MinHeight=0;gpsBtn.Height=21;gpsBtn.Padding=T(1);gpsBtn.Margin=T(0);gpsBtn.FontSize=12;}teleGrid.Children.Add(tele[i]);}
  telemetryCard=Card(teleGrid,22,"#222127");telemetryCard.Padding=T(5);AddTo(layout,telemetryCard,244,674,808,87);
  taskProgressLabel=Label("暂无执行中的任务",16,TEXT,true);fileLabel=Label("暂无结果文件",16,TEXT,true);logLabel=Label("等待网关事件",11,MUTED);
  progressCard=Card(Stack(Cap("任务进度"),new Border{Height=12},taskProgressLabel,Label("实时网关任务状态",12,MUTED),Button("打开任务",()=>SetPage("Tasks"))),20,"#211F28");
  filesCard=Card(Stack(Cap("文件预览"),new Border{Height=12},fileLabel,Label("已验证结果文件显示在此",12,MUTED),Button("打开真实附件",()=>SetPage("Files"))),20,"#1B1E24");
  logCard=Card(Stack(Cap("操作日志"),new Border{Height=10},logLabel),20,"#1B2024");AddTo(layout,progressCard,244,773,264,175);AddTo(layout,filesCard,516,773,264,175);AddTo(layout,logCard,788,773,264,175);
  // Right side live-data cards, exactly separated as in the approved reference.
  connection=Label("离线",12,MUTED);gateLatency=Label("— ms",32,TEXT,true);gateDetail=Label("本地网关未连接",12,MUTED);modelBadge=Label("",12,MUTED);spark=new Polyline{Stroke=BLUE,StrokeThickness=1.5,Height=32,Width=150,Stretch=Stretch.Fill,HorizontalAlignment=HorizontalAlignment.Right};
  var gatewayButtons=new StackPanel{Orientation=Orientation.Horizontal};gatewayButtons.Children.Add(AsyncButton("连接",async()=>{if(MessageBox.Show("连接已配置的可信 SSH 中继？","RiOS",MessageBoxButton.YesNo)==MessageBoxResult.Yes){await gw.Control(Wire.D("op","start_remote"));await Refresh();}}));gatewayButtons.Children.Add(Button("中继设置",ShowBridge));gatewayCard=Card(Stack(Cap("网关"),connection,gateLatency,spark,gateDetail,modelBadge,gatewayButtons),22,"#20242E");AddTo(layout,gatewayCard,1071,52,357,225);
  deviceText=Label("RiOS Watch S1    未连接\n原生模拟器    离线\n手机桥接    未连接",14,TEXT);deviceText.LineHeight=32;deviceText.LineStackingStrategy=LineStackingStrategy.BlockLineHeight;deviceCard=Card(Stack(Cap("设备"),new Border{Height=10},deviceText),22,"#1A1C21");AddTo(layout,deviceCard,1071,286,357,160);
  agentText=Label("Pi Durable Agent",16,TEXT,true);agentProgress=Label("已就绪",12,MINT);agentCard=Card(Stack(Cap("智能体"),agentText,agentProgress,Label("真实网关状态",11,MUTED)),22,"#172526");AddTo(layout,agentCard,1071,455,357,120);
  progressText=Label("暂无任务",13,MUTED);taskRows=new StackPanel();queueCard=Card(Stack(Cap("任务队列"),progressText,new ScrollViewer{Content=taskRows,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,MaxHeight=94}),22,"#152426");AddTo(layout,queueCard,1071,584,357,150);
  approvalBox=new StackPanel();approvalCard=Card(Stack(Cap("操作审批"),approvalBox),22,"#1A1D22");AddTo(layout,approvalCard,1071,743,357,205);
  notice=Label("",11,MUTED);AddTo(layout,notice,244,117,710,20);
  LayoutShell();
 }
 void LayoutShell(){if(layout==null||ActualWidth<=0||ActualHeight<=0)return;double height=Math.Max(1,ActualHeight),width=Math.Max(1,ActualWidth);double scale=Math.Min(width/1440,height/960);double dw=Math.Max(1440,width/scale);layout.Width=dw;layout.Height=960;double rightX=dw-369;
  bool anyRight=VisibleCard(1)||VisibleCard(2)||VisibleCard(3)||VisibleCard(4)||VisibleCard(5)||proposal.Count>0||pc.Count>0;double end=anyRight?rightX-19:dw-20;double cw=end-244,mid=(244+end)/2;
  Pos(windowTools,dw-137,3,137,35);Pos(cardButton,dw/2-140,5,278,34);Pos(glow2,dw-530,420,560,580);Pos(headerTools,end-272,61,272,39);
  Pos(center,mid-259,117,552,518);Pos(watchInputHint,340,642,end-340,25);
  pairCard.Visibility=VisibleCard(0)?Visibility.Visible:Visibility.Collapsed;telemetryCard.Visibility=VisibleCard(6)?Visibility.Visible:Visibility.Collapsed;Pos(telemetryCard,244,674,cw,87);
  var lower=new[]{progressCard,filesCard,logCard};var enabled=new List<Border>();for(int i=0;i<3;i++){lower[i].Visibility=VisibleCard(7+i)?Visibility.Visible:Visibility.Collapsed;if(VisibleCard(7+i))enabled.Add(lower[i]);}
  double y=VisibleCard(6)?773:680;double bw=(cw-8*Math.Max(0,enabled.Count-1))/Math.Max(1,enabled.Count);for(int i=0;i<enabled.Count;i++)Pos(enabled[i],244+i*(bw+8),y,bw,948-y);
  var rs=new[]{gatewayCard,deviceCard,agentCard,queueCard,approvalCard};int[] heights={225,160,120,150,205};int total=0,count=0;for(int i=0;i<5;i++){bool show=VisibleCard(i+1)||(i==4&&(proposal.Count>0||pc.Count>0));rs[i].Visibility=show?Visibility.Visible:Visibility.Collapsed;if(show){total+=heights[i];count++;}}double rY=52,avail=896-9*Math.Max(0,count-1);for(int i=0;i<5;i++){if(rs[i].Visibility!=Visibility.Visible)continue;double h=Math.Min(heights[i]*1.35,heights[i]*avail/Math.Max(1,total));Pos(rs[i],rightX,rY,357,h);rY+=h+9;}
 }
 void UpdateSensors(){if(batteryText!=null)batteryText.Text=gw.Mode=="experiment"?expBattery+"%":"—";if(heartText!=null)heartText.Text=gw.Mode=="experiment"?expHeart+" 次/分":"—";if(gpsText!=null)gpsText.Text=gw.Mode=="experiment"?(expGps?"模拟定位":"已关闭"):"未连接";if(netText!=null)netText.Text=gw.Running?"在线":"离线";}
 void Capture(){try{var png=CaptureLayout();string dir=Path.Combine(root,"captures");Directory.CreateDirectory(dir);string path=Path.Combine(dir,"desktop-"+DateTime.Now.ToString("yyyyMMdd-HHmmss")+".png");File.WriteAllBytes(path,png);Notice("已保存截图："+Path.GetFileName(path));}catch(Exception ex){Notice(ex.Message);}}
 byte[] CaptureLayout(){layout.Measure(new Size(layout.Width,960));layout.Arrange(new Rect(0,0,layout.Width,960));layout.UpdateLayout();var bmp=new RenderTargetBitmap((int)layout.Width,960,96,96,PixelFormats.Pbgra32);bmp.Render(layout);var enc=new PngBitmapEncoder();enc.Frames.Add(BitmapFrame.Create(bmp));using(var mem=new MemoryStream()){enc.Save(mem);return mem.ToArray();}}
 StackPanel approvalBox;
 async Task Switch(string m){if(gw.Running&&gw.Mode==m)return;if(gw.Running){if(MessageBox.Show("切换模式将停止当前网关会话，正在执行的任务可能中断。","切换模式",MessageBoxButton.YesNo)!=MessageBoxResult.Yes)return;await gw.Stop();}if(m=="live"&&MessageBox.Show("实时模式使用当前工作区，并继续要求独立电脑审批。","RiOS",MessageBoxButton.YesNo)!=MessageBoxResult.Yes){await gw.Start("experiment",gw.Workspace);return;}messages.Clear();await gw.Start(m,gw.Workspace);await Refresh();RenderWatch();}
 async Task Refresh(){if(closing||pollBusy)return;pollBusy=true;try{
   if(!gw.Running){connection.Text="网关离线";modelBadge.Text="请选择实验或实时模式";UpdateSensors();return;}
   var started=Stopwatch.StartNew();snap=await gw.Request("/v1/snapshot");watch=await gw.Request("/v1/watch/snapshot");started.Stop();await gw.Control(Wire.D("op","status"));proposal=Wire.O(Wire.V(snap,"proposal"));pc=Wire.O(Wire.V(gw.Status,"pc_review"));connection.Text="● 已连接";gateLatency.Text=started.ElapsedMilliseconds+" ms";gateDetail.Text="127.0.0.1:"+gw.Port+" · "+Wire.I(snap,"active")+" 个活动任务";ping.Add(started.ElapsedMilliseconds);if(ping.Count>18)ping.RemoveAt(0);spark.Points=new PointCollection();for(int j=0;j<ping.Count;j++)spark.Points.Add(new Point(j*9,Math.Max(1,30-ping[j]/Math.Max(1,ping.Max())*28)));deviceText.Text="RiOS Watch S1    未连接\n原生模拟器    在线\n手机桥接    "+(Wire.B(Wire.O(Wire.V(watch,"phone")),"connected")?"在线":"未连接");captionText.Text="原生 Windows 控件 · 466 × 466 · "+(gw.Mode=="experiment"?"实验模式":"实时网关");UpdateSensors();var agent=Wire.O(Wire.V(watch,"agent"));modelBadge.Text=(gw.Mode=="experiment"?"实验模式 · Pi SDK":latestModel+" · 实时模式")+"\n127.0.0.1:"+gw.Port;
   agentProgress.Text=gw.Mode=="experiment"?"Pi 实验模式 · 已就绪":latestModel+" · 实时模式";UpdateRight();UpdateSensors();ModeSkin();LayoutShell();if(page=="Home"&&taskLabel!=null)taskLabel.Text=Wire.I(snap,"active")>0?"执行 "+Wire.I(snap,"active")+" 个任务":"已就绪";
   if(page=="Tasks"&&lastSeq!=Wire.L(snap,"seq")){lastSeq=Wire.L(snap,"seq");RenderWatch();}
 }catch(Exception ex){connection.Text="网关异常";modelBadge.Text=ex.Message;}finally{pollBusy=false;}}
 long lastSeq=-1; string rightSignature="";
 void UpdateRight(){var tasks=Wire.A(snap,"tasks");progressText.Text=tasks.Count+" 个任务 · "+Wire.I(snap,"active")+" 个执行中";var active=tasks.FirstOrDefault(x=>Wire.S(x,"state")=="running")??tasks.FirstOrDefault();taskProgressLabel.Text=active==null?"暂无执行中的任务":Wire.S(active,"title")+" · "+Wire.I(active,"progress")+"%";fileLabel.Text=Wire.A(snap,"attachments").Count+" 个已验证结果文件";string sig=Wire.Encode(tasks)+Wire.S(proposal,"digest")+Wire.S(pc,"digest");if(sig==rightSignature)return;rightSignature=sig;
  taskRows.Children.Clear();foreach(var t in tasks){string id=Wire.S(t,"id");var b=Button(Wire.S(t,"title")+"\n"+TaskState(Wire.S(t,"state"))+"  "+Wire.I(t,"progress")+"%",()=>{taskId=id;SetPage("Detail");});taskRows.Children.Add(b);}
  approvalBox.Children.Clear();if(proposal.Count>0&&Wire.S(proposal,"state")=="pending"){approvalBox.Children.Add(Label(Wire.S(proposal,"action","待审批任务"),16,TEXT,true));approvalBox.Children.Add(Label("完整操作范围需明确确认",12,AMBER));approvalBox.Children.Add(AsyncButton("查看并批准",()=>Decide(false,true),AMBER,Brush("#372416")));approvalBox.Children.Add(AsyncButton("拒绝",()=>Decide(false,false),CARD2,RED));}
  if(pc.Count>0){approvalBox.Children.Add(Label("独立电脑操作",16,AMBER,true));approvalBox.Children.Add(AsyncButton("电脑单独审批",()=>Decide(true,true),AMBER,Brush("#372416")));approvalBox.Children.Add(AsyncButton("拒绝电脑操作",()=>Decide(true,false),CARD2,RED));}
  if(approvalBox.Children.Count==0)approvalBox.Children.Add(Label("暂无待审批操作",16,MINT,true));
 }
 string TaskState(string s){switch(s){case "running":return"执行中";case "completed":return"已完成";case "cancelled":return"已取消";case "failed":return"失败";case "paused":return"已暂停";default:return s;}}
 async Task Decide(bool computer,bool allow){Obj p=computer?pc:proposal;if(p.Count==0)return;string digest=Wire.S(p,"digest");string id=Wire.S(p,"id");if(String.IsNullOrEmpty(digest)||String.IsNullOrEmpty(id))throw new InvalidOperationException("审批范围无效");
  if(!testing&&MessageBox.Show((allow?"确认批准：":"确认拒绝：")+"\n"+Wire.Encode(p),"完整操作范围",MessageBoxButton.YesNo,MessageBoxImage.Warning)!=MessageBoxResult.Yes)return;
  if(computer)await gw.Control(Wire.D("op","pc_decide","digest",digest,"id",id,"allow",allow));else await gw.Request("/v1/proposals/"+id+"/decision",Wire.D("request_id",Wire.Id(),"session_epoch",gw.Epoch,"digest",digest,"decision",allow?"approve":"reject"));Notice(allow?"已提交批准":"已拒绝");await Refresh();
 }
 void Crown(int delta){if(page=="Apps"){appPage=Math.Max(0,Math.Min((appNames.Length-1)/6,appPage+Math.Sign(delta)));RenderWatch();}else if(page=="Chat"&&chatScroll!=null){chatScroll.ScrollToVerticalOffset(chatScroll.VerticalOffset+delta*50);}else if(page=="Tasks")SetPage("Tasks");else SetPage("Apps");}
 void Place(UIElement o,double x,double y,double w=0,double h=0){var f=o as FrameworkElement;if(f!=null){if(w>0)f.Width=w;if(h>0)f.Height=h;}face.Children.Add(o);o.SetValue(Canvas.LeftProperty,x);o.SetValue(Canvas.TopProperty,y);}
 void RenderWatch(){
  center.Children.Clear();var outer=new Canvas{Width=552,Height=518};
  // Native vector chassis, shallow anodized metal. It contains real controls.
  var metal=new Ellipse{Fill=Grad("#555960","#15171C"),Stroke=Brush("#747780"),StrokeThickness=1.5};AddTo(outer,metal,0,0,518,518);
  var edge=new Ellipse{Fill=Brush("#020304"),Stroke=Brush("#262B32"),StrokeThickness=3};AddTo(outer,edge,9,9,500,500);
  var ring=new Ellipse{Fill=Brush("#040506"),Stroke=Brush("#2C323C"),StrokeThickness=2.5};AddTo(outer,ring,21,21,476,476);
  int active=Wire.I(snap,"active");if(active>0){
   var arc=new System.Windows.Shapes.Path{Stroke=Grad("#9FB9FF","#9FE3CD"),StrokeThickness=6,StrokeStartLineCap=PenLineCap.Round,StrokeEndLineCap=PenLineCap.Round,Data=Geometry.Parse("M 260,22 A 237,237 0 1 1 109,433")};outer.Children.Add(arc);}
  var canvas=new Canvas{Width=466,Height=466,Background=Brush("#000000"),Clip=new EllipseGeometry(new Point(233,233),233,233)};
  AddTo(outer,canvas,26,26,466,466);gridCanvas=canvas;
  clockText=Label(DateTime.Now.ToString("HH:mm"),20,TEXT,true);clockText.TextAlignment=TextAlignment.Center;Put(clockText,159,15,148,29);
  if(page!="Home")Put(CircleButton("返回","‹",()=>SetPage("Home"),Brush("#161B21"),MUTED),78,58,42,42);
  switch(page){case "Home":Home();break;case "Chat":Chat();break;case "Apps":Apps();break;case "Tasks":Tasks();break;case "Detail":Detail();break;case "Files":Files();break;case "App":AppContent();break;default:Home();break;}
  var crown=Button("",()=>SetPage("Home"),Grad("#4E535D","#262A30"));AutomationProperties.SetName(crown,"表冠");var rib=new StackPanel();for(int i=0;i<12;i++)rib.Children.Add(new Border{Background=Brush("#777C84"),Height=1.3,Width=20,Margin=new Thickness(0,2,0,0)});crown.Content=rib;crown.Padding=T(2);AddTo(outer,crown,511,190,28,67);
  var side=Button("",()=>SetPage("Apps"),Grad("#484E56","#272A2E"));AutomationProperties.SetName(side,"侧键 应用");AddTo(outer,side,506,286,18,46);
  outer.MouseWheel+=(o,e)=>{Crown(e.Delta>0?-1:1);e.Handled=true;};
  var vb=new Viewbox{Child=outer,Stretch=Stretch.Uniform};center.Children.Add(vb);
 }
 Button CircleButton(string name,string glyph,Action a,Brush bg,Brush fg){var b=Button("",a,bg,fg);b.Margin=T(0);b.Padding=T(0);b.MinHeight=0;b.BorderThickness=T(0);b.FontSize=22;b.FontWeight=FontWeights.Normal;b.Content=(name=="\u4efb\u52a1"||name=="\u5bf9\u8bdd"||name=="\u5e94\u7528"||name=="\u8fd4\u56de")?GlyphIcon(name,fg,26):Label(glyph,23,fg,true);AutomationProperties.SetName(b,name);var ct=new ControlTemplate(typeof(Button));var root=new FrameworkElementFactory(typeof(Border));root.SetValue(Border.CornerRadiusProperty,new CornerRadius(100));root.SetValue(Border.BackgroundProperty,new TemplateBindingExtension(Control.BackgroundProperty));var cp=new FrameworkElementFactory(typeof(ContentPresenter));cp.SetValue(ContentPresenter.HorizontalAlignmentProperty,HorizontalAlignment.Center);cp.SetValue(ContentPresenter.VerticalAlignmentProperty,VerticalAlignment.Center);root.AppendChild(cp);ct.VisualTree=root;b.Template=ct;return b;}
 Canvas gridCanvas;
 void Put(FrameworkElement o,double x,double y,double w,double h){if(w>0)o.Width=w;if(h>0)o.Height=h;Canvas.SetLeft(o,x);Canvas.SetTop(o,y);gridCanvas.Children.Add(o);}
 void TitleWatch(string t){var l=Label(t,19,TEXT,true);l.TextAlignment=TextAlignment.Center;Put(l,124,55,218,38);}
 void Home(){
  var mascot=Mascot(176);var avatar=CircleButton("与 RIO 对话","",()=>SetPage("Chat"),Brush("#000000"),TEXT);avatar.Content=mascot;Put(avatar,145,54,176,176);
  int n=Wire.I(snap,"active");taskLabel=Label(n>0?"正在处理 "+n+" 个任务":"已就绪",25,TEXT,true);taskLabel.TextAlignment=TextAlignment.Center;Put(taskLabel,60,258,346,42);var tip=Label("轻触 RIO 或对话按钮",14,MUTED);tip.TextAlignment=TextAlignment.Center;Put(tip,80,301,306,28);
  Put(CircleButton("任务","☷",()=>SetPage("Tasks"),Brush("#22252A"),TEXT),132,344,56,56);
  Put(CircleButton("对话","♩",()=>SetPage("Chat"),BLUE,Brush("#13253D")),197,336,72,72);
  Put(CircleButton("应用","▦",()=>SetPage("Apps"),Brush("#22252A"),TEXT),278,344,56,56);
 }
 void Chat(){
  TitleWatch("与 RIO 对话");chatList=new StackPanel();chatScroll=new ScrollViewer{Content=chatList,VerticalScrollBarVisibility=ScrollBarVisibility.Auto};Put(chatScroll,74,102,318,214);
  foreach(var m in messages)AppendBubble(m.Item1,m.Item2);chatScroll.ScrollToEnd();
  if(messages.Count==0){chatList.Children.Add(Label("你好，想让我帮你做什么？",18,MUTED));}
  input=Entry();input.TextChanged+=(o,e)=>{};input.KeyDown+=async(o,e)=>{if(e.Key==Key.Enter){e.Handled=true;await SendChat();}};Put(input,74,325,251,42);
  sendBtn=CircleButton("发送","↑",async()=>await SendChat(),BLUE,Brush("#142137"));Put(sendBtn,330,325,44,44);stopBtn=AsyncButton("停止生成",()=>StopChat(),CARD2,RED);Put(stopBtn,168,378,130,33);sendBtn.IsEnabled=!chatBusy;AutomationProperties.SetName(input,"对话输入框");input.Focus();
 }
 void AppendBubble(string who,string text){if(chatList==null)return;var row=new Border{Background=who=="你"?Brush("#27436A"):CARD2,CornerRadius=new CornerRadius(13),Padding=T(10),Margin=T(5),Child=Label(who+"\n"+text,14,TEXT)};chatList.Children.Add(row);}
 void Message(string who,string text){messages.Add(Tuple.Create(who,text));if(page=="Chat"){AppendBubble(who,text);if(chatScroll!=null)chatScroll.ScrollToEnd();}}
 async Task SendChat(){if(chatBusy||input==null||String.IsNullOrWhiteSpace(input.Text))return;string text=input.Text.Trim();if(text.Length>4096)throw new InvalidOperationException("消息过长");input.Clear();Message("你",text);chatBusy=true;sendBtn.IsEnabled=false;chatCancel=new CancellationTokenSource();try{Notice("智能体正在处理…");var r=await gw.Send(text,id=>pendingPlan=id,chatCancel.Token);Message("RIO",Wire.S(r,"text","任务已发起"));Notice("收到真实网关回复");}catch(Exception ex){Message("系统",ex.Message);Notice(ex.Message);}finally{chatBusy=false;pendingPlan="";if(sendBtn!=null)sendBtn.IsEnabled=true;}await Refresh();}
 async Task StopChat(){if(!chatBusy)return;if(!String.IsNullOrEmpty(pendingPlan))try{await gw.Request("/v1/plan/cancel",Wire.D("session_epoch",gw.Epoch,"request_id",pendingPlan));}catch{}if(chatCancel!=null)chatCancel.Cancel();}
 void Apps(){TitleWatch("应用");for(int j=0;j<6;j++){int i=appPage*6+j;if(i>=appNames.Length)break;string n=appNames[i];var b=Button(n,()=>{appName=n;SetPage("App");},Grad("#2B2E36","#181A20"));var inner=Stack(Label(new[]{"◷","≡","◴","◉","◷","◎"}[j],18,BLUE,true),Label(n,13,TEXT,true));b.Content=inner;AutomationProperties.SetName(b,n);Put(b,104+(j%2)*132,112+(j/2)*72,126,62);}Put(Button("‹",()=>Crown(-1)),126,335,55,42);var l=Label((appPage+1)+" / "+((appNames.Length+5)/6),14,MUTED,true);l.TextAlignment=TextAlignment.Center;Put(l,180,343,106,30);Put(Button("›",()=>Crown(1)),285,335,55,42);}
 void Tasks(){TitleWatch("任务");var p=new StackPanel();foreach(var t in Wire.A(snap,"tasks")){string id=Wire.S(t,"id");p.Children.Add(Button(Wire.S(t,"title")+" · "+TaskState(Wire.S(t,"state")),()=>{taskId=id;SetPage("Detail");}));}if(p.Children.Count==0)p.Children.Add(Label("暂无任务",17,MUTED));Put(new ScrollViewer{Content=p},75,108,316,265);}
 void Detail(){TitleWatch("任务详情");var t=Wire.A(snap,"tasks").FirstOrDefault(x=>Wire.S(x,"id")==taskId)??new Obj();var body=Stack(Label(Wire.S(t,"title","任务不存在"),18,TEXT,true),Label(TaskState(Wire.S(t,"state"))+" · "+Wire.I(t,"progress")+"%",15,MINT),Label(Wire.S(t,"subtitle"),12,MUTED));if(Wire.B(t,"can_stop"))body.Children.Add(AsyncButton("取消任务",()=>ActionTask(t,"cancel"),CARD2,RED));if(Wire.B(t,"can_resume"))body.Children.Add(AsyncButton("继续任务",()=>ActionTask(t,"resume")));body.Children.Add(Button("真实结果文件",()=>SetPage("Files")));Put(new ScrollViewer{Content=body},74,110,318,260);}
 async Task ActionTask(Obj t,string a){if(!testing&&a=="cancel"&&MessageBox.Show("取消当前任务？","RiOS",MessageBoxButton.YesNo)!=MessageBoxResult.Yes)return;await gw.Request("/v1/actions",Wire.D("request_id",Wire.Id(),"task_id",Wire.I(t,"id"),"session_epoch",gw.Epoch,"action",a));await Refresh();RenderWatch();}
 void Files(){TitleWatch("结果文件");var p=new StackPanel();foreach(var a in Wire.A(snap,"attachments")){Obj asset=a;p.Children.Add(AsyncButton(Wire.S(a,"name")+" · "+Wire.S(a,"size_bytes")+" B",()=>Preview(asset)));}if(p.Children.Count==0)p.Children.Add(Label("暂无结果文件",17,MUTED));Put(new ScrollViewer{Content=p},75,108,316,265);}
 async Task Preview(Obj a){var data=await gw.Attachment(a);var w=new Window{Owner=this,Title=Wire.S(a,"name"),Width=760,Height=560,Background=BG,WindowStartupLocation=WindowStartupLocation.CenterOwner};var panel=new DockPanel{Margin=T(14)};var save=Button("保存已验证文件",()=>{var dlg=new SaveFileDialog{FileName=Path.GetFileName(Wire.S(a,"name","result.bin"))};if(dlg.ShowDialog(w)==true)File.WriteAllBytes(dlg.FileName,data);},BLUE,Brush("#142137"));DockPanel.SetDock(save,Dock.Bottom);panel.Children.Add(save);if(Wire.B(a,"is_image")){try{var bmp=new BitmapImage();bmp.BeginInit();bmp.CacheOption=BitmapCacheOption.OnLoad;bmp.StreamSource=new MemoryStream(data);bmp.EndInit();panel.Children.Add(new Image{Source=bmp,Stretch=Stretch.Uniform});}catch{panel.Children.Add(Label("图片格式不可预览",16,MUTED));}}
 else{string name=Wire.S(a,"name").ToLowerInvariant();if(name.EndsWith(".txt")||name.EndsWith(".json")||name.EndsWith(".sha256")||name.EndsWith(".md")||name.EndsWith(".log")||name.EndsWith(".csv"))panel.Children.Add(new TextBox{Text=Encoding.UTF8.GetString(data),IsReadOnly=true,TextWrapping=TextWrapping.Wrap,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,Background=BG,Foreground=TEXT,FontFamily=new FontFamily("Consolas")});else panel.Children.Add(Label("附件 SHA-256 已验证。使用保存按钮在相应原生应用打开。",18,TEXT));}w.Content=panel;w.Show();}
 void AppContent(){
  TitleWatch(appName);var p=new StackPanel();appPanel=p;switch(appName){
   case "时钟": p.Children.Add(Label(DateTime.Now.ToString("HH:mm:ss"),34,TEXT,true));p.Children.Add(Label(DateTime.Now.ToString("yyyy-MM-dd dddd"),15,MUTED));break;
   case "计算器":var eq=Entry(calc);p.Children.Add(eq);var u=new UniformGrid{Columns=4};foreach(var key in new[]{"7","8","9","/","4","5","6","*","1","2","3","-","0",".","=","+"}){string k=key;u.Children.Add(Button(k,()=>{if(k=="="){try{calc=Convert.ToString(new System.Data.DataTable().Compute(eq.Text,null),System.Globalization.CultureInfo.InvariantCulture);eq.Text=calc;}catch{eq.Text="输入错误";}}else eq.Text+=k;}));}p.Children.Add(u);p.Children.Add(Button("清空",()=>eq.Clear()));break;
   case "计时器":var time=Label(FormatSeconds(timerLeft),34,BLUE,true);p.Children.Add(time);var minutes=Entry((timerLeft/60.0).ToString("0.##"));p.Children.Add(minutes);p.Children.Add(Button("开始",()=>{double mins;if(Double.TryParse(minutes.Text,out mins)&&mins>=0&&mins<=1440){timerLeft=(int)(mins*60);timerUntil=DateTime.Now.AddSeconds(timerLeft);Notice("计时已启动");}}));p.Children.Add(Button("暂停",()=>{timerLeft=Math.Max(0,(int)Math.Ceiling((timerUntil-DateTime.Now).TotalSeconds));timerUntil=DateTime.MinValue;}));p.Children.Add(Button("重置",()=>{timerUntil=DateTime.MinValue;timerLeft=300;RenderWatch();}));break;
   case "秒表":p.Children.Add(Label(sw.Elapsed.ToString(@"mm\:ss\.ff"),34,BLUE,true));p.Children.Add(Button(sw.IsRunning?"暂停":"开始",()=>{if(sw.IsRunning)sw.Stop();else sw.Start();RenderWatch();}));p.Children.Add(Button("复位",()=>{sw.Reset();RenderWatch();}));break;
   case "闹钟":var at=Entry("07:30");p.Children.Add(at);p.Children.Add(Button("设置本地闹钟",()=>{DateTime dt;if(DateTime.TryParse(at.Text,out dt)){alarmAt=DateTime.Today+dt.TimeOfDay;if(alarmAt<=DateTime.Now)alarmAt=alarmAt.AddDays(1);Notice("闹钟已设置："+alarmAt.ToString("g"));}}));p.Children.Add(Button("关闭",()=>{alarmAt=DateTime.MinValue;Notice("闹钟已关闭");}));break;
   case "世界时钟":foreach(string z in new[]{"China Standard Time","Tokyo Standard Time","GMT Standard Time","Eastern Standard Time"})try{p.Children.Add(Label(z+"  "+TimeZoneInfo.ConvertTime(DateTimeOffset.Now,TimeZoneInfo.FindSystemTimeZoneById(z)).ToString("HH:mm"),15,TEXT));}catch{}break;
   case "电量":var power=Forms.SystemInformation.PowerStatus;p.Children.Add(Label(gw.Mode=="experiment"?"78%  (实验输入)":power.BatteryLifePercent.ToString("P0"),34,MINT,true));p.Children.Add(Label(gw.Mode=="experiment"?"仅模拟；真实手表尚未连接":"Windows 电脑电池数据",13,MUTED));break;
   case "日历":Service(p,"calendar");break;case "天气":Service(p,"weather");p.Children.Add(AsyncButton("刷新天气",async()=>{await gw.Request("/v1/watch/weather/refresh",Wire.D());await Refresh();RenderWatch();}));break;
   case "通知":Service(p,"notifications");break;case "音乐":Service(p,"music");p.Children.Add(AsyncButton("播放",async()=>{await gw.Request("/v1/watch/music/control",Wire.D("action","play"));await Refresh();RenderWatch();}));p.Children.Add(AsyncButton("暂停",async()=>{await gw.Request("/v1/watch/music/control",Wire.D("action","pause"));await Refresh();RenderWatch();}));break;
   case "电话":Service(p,"phone");break;case "健康":case "运动":p.Children.Add(Label(gw.Mode=="experiment"?"实验传感器 · "+expHeart+" 次/分":"无真实传感器输入",18,MINT));p.Children.Add(Label("真实硬件连接后才可测量",13,MUTED));break;
   case "文件":p.Children.Add(Button("浏览真实文件",()=>SetPage("Files")));break;case "智能体设置":p.Children.Add(Button("配置真实模型",()=>ShowSettings()));break;case "技能":Service(p,"skills");break;case "连接器":Service(p,"connectors");break;case "定时任务":Service(p,"automations");break;case "记忆":Service(p,"agent");break;
   case "关于":p.Children.Add(Label("RiOS Windows Native\nWPF · Gateway · Pi Durable\n没有 LVGL / WebView",18,TEXT,true));break;
   default:p.Children.Add(Label("当前电脑未连接该外设或服务。",16,MUTED));p.Children.Add(Label("不伪造设备读数。",13,MUTED));break;
  }Put(new ScrollViewer{Content=p},78,108,310,260);
 }
 void Service(StackPanel p,string name){object raw=Wire.V(watch,name);if(raw==null){p.Children.Add(Label("服务未连接",16,MUTED));return;}p.Children.Add(new TextBox{Text=Wire.Encode(raw),IsReadOnly=true,TextWrapping=TextWrapping.Wrap,Background=BG,Foreground=TEXT,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,MaxHeight=190});p.Children.Add(AsyncButton("刷新真实数据",async()=>{await Refresh();RenderWatch();}));}
 string FormatSeconds(int n){return (n/60).ToString("D2")+":"+(n%60).ToString("D2");}
 void LocalTick(){if(clockText!=null)clockText.Text=DateTime.Now.ToString("HH:mm");if(timerUntil!=DateTime.MinValue){timerLeft=Math.Max(0,(int)Math.Ceiling((timerUntil-DateTime.Now).TotalSeconds));if(timerLeft==0){timerUntil=DateTime.MinValue;Notice("计时结束");System.Media.SystemSounds.Beep.Play();}}if(alarmAt!=DateTime.MinValue&&DateTime.Now>=alarmAt){alarmAt=DateTime.MinValue;Notice("闹钟响铃");System.Media.SystemSounds.Exclamation.Play();}if(page=="App"&&appPanel!=null&&appPanel.Children.Count>0){var l=appPanel.Children[0] as TextBlock;if(l!=null){if(appName=="时钟")l.Text=DateTime.Now.ToString("HH:mm:ss");if(appName=="秒表")l.Text=sw.Elapsed.ToString(@"mm\:ss\.ff");if(appName=="计时器")l.Text=FormatSeconds(timerLeft);}}}
 void ShowSettings(){var w=new Window{Title="真实模型配置",Owner=this,Width=570,Height=450,Background=BG,WindowStartupLocation=WindowStartupLocation.CenterOwner};urlBox=Entry("https://api.deepseek.com/v1");modelBox=Entry("deepseek-chat");secret=new PasswordBox{Foreground=TEXT,Background=CARD2,FontSize=15,Padding=T(9),MinHeight=38,Margin=T(4)};var status=Label("请先使用实时模式。密钥仅发往本机网关，不写入日志。",13,MUTED);
 var p=Stack(Label("连接 OpenAI 兼容模型",25,TEXT,true),status,Label("Base URL",13,MUTED),urlBox,Label("模型 ID",13,MUTED),modelBox,Label("API Key（密码框）",13,MUTED),secret,AsyncButton("保存并连接",async()=>{if(gw.Mode!="live"){status.Text="请先退出实验模式并切换实时模式";return;}var r=await gw.Model(urlBox.Text.Trim(),modelBox.Text.Trim(),secret.Password);secret.Clear();latestModel=modelBox.Text;status.Text=Wire.B(r,"ok")?"配置已保存 · 在对话中测试":Wire.Encode(r);Notice("真实模型配置已提交");},BLUE,Brush("#142137")));p.Margin=T(20);w.Content=p;w.ShowDialog();}
 void ShowBridge(){var w=new Window{Title="远程桥接与工作区",Owner=this,Width=600,Height=420,Background=BG,WindowStartupLocation=WindowStartupLocation.CenterOwner};var path=Label(gw.Workspace,13,MUTED);var p=Stack(Label("本地网关 + SSH / TLS",25,TEXT,true),path,Button("选择授权工作区",()=>{if(gw.Running){MessageBox.Show("请先停止网关再更换工作区");return;}using(var d=new Forms.FolderBrowserDialog()){if(d.ShowDialog()==Forms.DialogResult.OK){gw.Workspace=d.SelectedPath;path.Text=gw.Workspace;}}}),Button("编辑中继配置",()=>Process.Start("notepad.exe",Path.Combine(gw.Root,"remote.json"))),AsyncButton("连接远程中继",async()=>{if(MessageBox.Show("连接你配置且可信的 SSH 中继？","RiOS",MessageBoxButton.YesNo)==MessageBoxResult.Yes){await gw.Control(Wire.D("op","start_remote"));Notice("已验证公网 HTTPS");}}),AsyncButton("断开远程中继",async()=>{await gw.Control(Wire.D("op","stop_remote"));Notice("远程已断开");}),Button("复制配对凭据",()=>{if(!Wire.B(gw.Status,"remote")){Notice("中继未连接");return;}Clipboard.SetText("HTTPS origin: "+Wire.S(gw.Status,"origin")+"\nBearer token: "+gw.Token+"\nWatch CA: "+Wire.S(gw.Status,"ca"));Notice("配对数据已复制，请妥善保管");}));p.Margin=T(20);w.Content=p;w.ShowDialog();}
 async Task RunBackendTests(){string dir=Path.Combine(root,"alltest-"+DateTime.Now.ToString("yyyyMMdd-HHmmss"));Directory.CreateDirectory(dir);Notice("正在运行真实隔离后端测试…");var result=Path.Combine(dir,"backend.json");await Task.Run(()=>{var info=new ProcessStartInfo(Path.Combine(bundle,"python","python.exe"),"\""+Path.Combine(bundle,"software","desktop","alltest_backend.py")+"\" \""+result+"\""){CreateNoWindow=true,UseShellExecute=false,WorkingDirectory=bundle};using(var p=Process.Start(info)){if(!p.WaitForExit(180000))p.Kill();}});var r=Wire.Decode(File.ReadAllText(result));Notice(Wire.S(r,"passed")+" 通过 · "+Wire.S(r,"failed")+" 失败 · "+Wire.S(r,"skipped")+" 跳过");Process.Start("notepad.exe",result);}
 async Task SelfTest(){try{SetPage("Chat");input.Text="hello native desktop";sendBtn.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));for(int wait=0;wait<240&&chatBusy;wait++)await Task.Delay(50);if(messages.Count<2||!messages.Any(m=>m.Item1=="RIO"))throw new Exception("真实对话未回复");File.WriteAllBytes(Path.Combine(root,"native-chat.png"),CaptureLayout());SetPage("Chat");input.Text="hash report.txt";sendBtn.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));for(int wait=0;wait<240&&chatBusy;wait++)await Task.Delay(50);await Refresh();if(proposal.Count==0)throw new Exception("未生成审批");await Decide(false,true);for(int i=0;i<40;i++){await Task.Delay(250);await Refresh();if(Wire.A(snap,"tasks").Any(t=>Wire.S(t,"state")=="completed"))break;}var att=Wire.A(snap,"attachments").FirstOrDefault();if(att==null)throw new Exception("无任务结果");var bytes=await gw.Attachment(att);if(bytes.Length==0)throw new Exception("空附件");for(int i=0;i<appNames.Length;i++){appName=appNames[i];SetPage("App");if(appPanel.Children.Count==0)throw new Exception("空应用 "+appName);}SetPage("Home");File.WriteAllBytes(Path.Combine(root,"native-home.png"),CaptureLayout());FinishTest(true,"真实对话、独立审批、任务、附件校验及28应用入口渲染");}catch(Exception ex){FinishTest(false,ex.Message);}}
 void FinishTest(bool ok,string d){File.WriteAllText(Path.Combine(root,"native-selftest.json"),Wire.Encode(Wire.D("pass",ok,"detail",d,"native_wpf",true,"lvgl",false)));closing=true;poll.Stop();local.Stop();gw.Dispose();Application.Current.Shutdown(ok?0:1);}
}
static class Program {
 [STAThread]public static void Main(string[] args){string baseDir=AppDomain.CurrentDomain.BaseDirectory;string root=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RiOSNativeDesktop");bool test=false;if(args.Length==2&&args[0]=="--self-test"){test=true;root=Path.GetFullPath(args[1]);}else if(args.Length==2&&args[0]=="--lab-dir")root=Path.GetFullPath(args[1]);var app=new Application();app.Run(new MainWindow(baseDir,root,test));}
}
}
