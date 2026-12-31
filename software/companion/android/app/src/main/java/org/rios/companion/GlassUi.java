package org.rios.companion;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.widget.*;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/** Original native art and reusable controls for the approved Liquid Glass concept. */
final class GlassUi {
    static final int INK=0xfff2f3fa, MUTED=0xff9ca4b9, FAINT=0xff788198;
    static final int BLUE=0xffb7cffc, MINT=0xffa5ebc7, LILAC=0xffc7b5ee, RED=0xffff9a97;
    static final int BG=0xff080a10, GLASS=0x9d262a37;
    final Context context;final Typeface family;
    GlassUi(Context context){
        this.context=context;Typeface f;
        try{f=context.getResources().getFont(R.font.google_sans_flex);}catch(RuntimeException e){f=Typeface.create("sans-serif",0);}
        family=f;
    }
    int dp(float v){return Math.round(v*context.getResources().getDisplayMetrics().density);}
    Typeface font(int weight){return Typeface.create(family,weight,false);}
    LinearLayout column(){LinearLayout l=new LinearLayout(context);l.setOrientation(LinearLayout.VERTICAL);return l;}
    LinearLayout row(){LinearLayout l=new LinearLayout(context);l.setOrientation(LinearLayout.HORIZONTAL);l.setGravity(Gravity.CENTER_VERTICAL);return l;}
    void gap(LinearLayout l,int n){View v=new View(context);add(l,v,n,0);}
    void add(LinearLayout l,View v,int h,int top){LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,h<0?h:dp(h));p.topMargin=dp(top);l.addView(v,p);}
    void center(LinearLayout l,View v,int w,int h,int top){
        LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(w<0?w:dp(w),h<0?h:dp(h));p.gravity=Gravity.CENTER_HORIZONTAL;p.topMargin=dp(top);l.addView(v,p);
    }
    TextView text(String s,float size,int ink,int weight){
        TextView t=new TextView(context);t.setText(s);t.setTextSize(size);t.setTextColor(ink);t.setTypeface(font(weight));
        t.setIncludeFontPadding(false);t.setLineSpacing(dp(2),1.01f);return t;
    }
    TextView label(LinearLayout l,String s,float size,int ink,int weight,int top){TextView t=text(s,size,ink,weight);add(l,t,-2,top);return t;}
    TextView centered(LinearLayout l,String s,float size,int ink,int weight,int top){TextView t=text(s,size,ink,weight);t.setGravity(Gravity.CENTER);add(l,t,-2,top);return t;}
    TextView eyebrow(LinearLayout l,String s,int color,int top){TextView t=label(l,s,10,color,550,top);t.setLetterSpacing(.15f);return t;}
    GradientDrawable solid(int c,float radius){GradientDrawable d=new GradientDrawable();d.setColor(c);d.setCornerRadius(dp(radius));return d;}
    GradientDrawable glass(float radius){
        GradientDrawable d=new GradientDrawable(GradientDrawable.Orientation.TL_BR,new int[]{0xc02e3441,0x92302a43,0x8c1c2633});d.setCornerRadius(dp(radius));d.setStroke(dp(.7f),0x6ab8bfd2);return d;
    }
    GradientDrawable glassPill(float radius){
        GradientDrawable d=new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,new int[]{0x80505b70,0x5c222d40});d.setCornerRadius(dp(radius));d.setStroke(dp(.7f),0x539daec5);return d;
    }
    GradientDrawable primary(float radius){
        GradientDrawable d=new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,new int[]{0xfff5f6fa,0xffd5d9e1,0xffbcc2cc});d.setCornerRadius(dp(radius));d.setStroke(dp(.6f),0xffeef0f6);return d;
    }
    RippleDrawable ripple(Drawable base,float radius){return new RippleDrawable(ColorStateList.valueOf(0x33b8cafa),base,solid(Color.WHITE,radius));}
    LinearLayout card(LinearLayout root,int padding,int top){
        LinearLayout c=column();c.setPadding(dp(padding),dp(padding),dp(padding),dp(padding));c.setBackground(glass(24));add(root,c,-2,top);return c;
    }
    void divider(LinearLayout p){View v=new View(context);v.setBackgroundColor(0x2d98a6bf);add(p,v,1,1);}
    Button button(LinearLayout p,String text,boolean prominent,Runnable action,int top){return button(p,text,prominent,false,action,top);}
    Button button(LinearLayout p,String text,boolean prominent,boolean destructive,Runnable action,int top){
        Button b=new Button(context);b.setText(text);b.setTextSize(15);b.setAllCaps(false);b.setTypeface(font(560));b.setLetterSpacing(0);
        b.setMinHeight(dp(52));b.setMinimumHeight(dp(52));b.setPadding(dp(13),dp(10),dp(13),dp(10));b.setGravity(Gravity.CENTER);b.setStateListAnimator(null);
        Drawable bg=prominent?primary(28):destructive?solid(0x5c713c43,28):glassPill(28);
        StateListDrawable states=new StateListDrawable();
        states.addState(new int[]{-android.R.attr.state_enabled},solid(0x4c617085,28));
        states.addState(new int[]{},ripple(bg,28));b.setBackground(states);
        b.setTextColor(new ColorStateList(new int[][]{new int[]{-android.R.attr.state_enabled},new int[]{}},new int[]{0xff717b91,prominent?0xff191b22:destructive?RED:INK}));
        b.setOnClickListener(v->action.run());add(p,b,-2,top);return b;
    }
    View link(String s,Runnable action){
        TextView t=text(s,13,MUTED,450);t.setGravity(Gravity.CENTER);t.setMinHeight(dp(44));t.setOnClickListener(v->action.run());t.setFocusable(true);return t;
    }
    EditText field(LinearLayout p,String title,String hint,boolean secret,int top){
        label(p,title,12,MUTED,500,top);
        EditText e=new EditText(context);e.setSingleLine(true);e.setHint(hint);e.setSaveEnabled(false);
        e.setInputType(android.text.InputType.TYPE_CLASS_TEXT|(secret?android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD:android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        e.setTextSize(15);e.setTextColor(INK);e.setHintTextColor(FAINT);e.setTypeface(font(430));e.setPadding(dp(14),dp(12),dp(14),dp(12));
        GradientDrawable bd=solid(0x55212940,14);bd.setStroke(dp(.7f),0x7d8794b1);e.setBackground(bd);e.setMinHeight(dp(48));e.setContentDescription(title);add(p,e,-2,6);return e;
    }
    LinearLayout iconCircle(String kind,int color,boolean selected){
        LinearLayout frame=row();frame.setGravity(Gravity.CENTER);frame.setBackground(selected?solid(0x576a89ad,28):glassPill(22));
        frame.addView(icon(kind,color),new LinearLayout.LayoutParams(dp(20),dp(20)));return frame;
    }
    View icon(String kind,int color){return new Icon(context,kind,color);}
    LinearLayout circularButton(String icon,Runnable onClick){
        LinearLayout v=iconCircle(icon,INK,false);v.setOnClickListener(w->onClick.run());v.setFocusable(true);return v;
    }
    Switch toggle(){
        Switch s=new Switch(context);s.setShowText(false);s.setSaveEnabled(false);s.setMinHeight(dp(44));s.setMinimumWidth(dp(50));s.setSwitchMinWidth(dp(46));
        s.setThumbTintList(new ColorStateList(new int[][]{new int[]{-android.R.attr.state_enabled},new int[]{android.R.attr.state_checked},new int[]{}},new int[]{0xff7c8595,0xfff4f6fd,0xffeceef5}));
        s.setTrackTintList(new ColorStateList(new int[][]{new int[]{-android.R.attr.state_enabled},new int[]{android.R.attr.state_checked},new int[]{}},new int[]{0xff343d51,BLUE,0xff545366}));return s;
    }
    void toggleRow(LinearLayout p,String icon,String title,String sub,CompoundButton toggle,Runnable secondary){
        LinearLayout r=row();r.setMinimumHeight(dp(65));r.setPadding(0,dp(9),0,dp(9));add(p,r,-2,0);
        LinearLayout badge=iconCircle(icon,INK,false);r.addView(badge,new LinearLayout.LayoutParams(dp(34),dp(34)));
        LinearLayout words=column();LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-2,1);lp.leftMargin=dp(12);lp.rightMargin=dp(8);r.addView(words,lp);
        label(words,title,15,INK,500,0);if(sub!=null&&!sub.isEmpty())label(words,sub,12,MUTED,400,4);
        toggle.setContentDescription(title);r.addView(toggle,new LinearLayout.LayoutParams(dp(54),dp(44)));
        if(secondary!=null){words.setOnClickListener(v->secondary.run());words.setFocusable(true);}
    }
    TextView rowLink(LinearLayout p,String kind,String name,String value,Runnable action){
        LinearLayout r=row();r.setMinimumHeight(dp(58));r.setPadding(0,dp(8),0,dp(8));add(p,r,-2,0);
        r.addView(iconCircle(kind,INK,false),new LinearLayout.LayoutParams(dp(34),dp(34)));
        TextView title=text(name,15,INK,480);LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-2,1);lp.leftMargin=dp(12);r.addView(title,lp);
        TextView detail=text(value,13,MUTED,400);detail.setMaxWidth(dp(110));detail.setMaxLines(2);detail.setEllipsize(android.text.TextUtils.TruncateAt.END);detail.setGravity(Gravity.END);r.addView(detail,new LinearLayout.LayoutParams(-2,-2));
        if(action!=null){r.addView(icon("chevron",FAINT),new LinearLayout.LayoutParams(dp(18),dp(18)));r.setFocusable(true);r.setOnClickListener(v->action.run());}
        return detail;
    }
    Aurora aurora(){return new Aurora(context);}
    View seed(){return new View(context){
        final Bitmap asset=BitmapFactory.decodeResource(getResources(),R.drawable.rios_seed);
        final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
        {setContentDescription("RIO");}
        @Override protected void onDraw(Canvas c){float size=Math.min(getWidth(),getHeight());float x=(getWidth()-size)/2,y=(getHeight()-size)/2;
            if(asset!=null){paint.setColor(Color.WHITE);c.drawBitmap(asset,null,new RectF(x,y,x+size,y+size),paint);}
            paint.setColor(0xff171923);c.drawRoundRect(x+size*.35f,y+size*.48f,x+size*.41f,y+size*.59f,size*.025f,size*.025f,paint);
            c.drawRoundRect(x+size*.59f,y+size*.48f,x+size*.65f,y+size*.59f,size*.025f,size*.025f,paint);}
    };}
    View localWatchArt(){return new View(context){
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
        final Bitmap asset=BitmapFactory.decodeResource(getResources(),R.drawable.rios_seed);
        {setContentDescription("RiOS Watch illustration");setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);}
        @Override protected void onDraw(Canvas c){float x=getWidth()/2f,y=getHeight()/2f,r=Math.min(x,y)*.72f;
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(dp(.7f));p.setColor(0x475c85d3);for(float f:new float[]{1.14f,1.30f})c.drawCircle(x,y,r*f,p);
            p.setStyle(Paint.Style.FILL);p.setShader(new LinearGradient(x-r,y-r,x+r,y+r,new int[]{0xfff0f3fb,0xff64758f,0xffcbd4e3},null,Shader.TileMode.CLAMP));c.drawCircle(x,y,r,p);p.setShader(null);p.setColor(0xff05070d);c.drawCircle(x,y,r*.92f,p);
            float h=r*.54f;if(asset!=null){p.setColor(Color.WHITE);c.drawBitmap(asset,null,new RectF(x-h,y-h,x+h,y+h),p);}
            p.setColor(0xff171923);c.drawRoundRect(x-h*.30f,y-h*.06f,x-h*.19f,y+h*.14f,h*.05f,h*.05f,p);c.drawRoundRect(x+h*.19f,y-h*.06f,x+h*.30f,y+h*.14f,h*.05f,h*.05f,p);
        }
    };}
    WatchFace watch(boolean orbit,boolean animated,boolean linked){return new WatchFace(context,orbit,animated,linked,family);}
    View wave(){return new Wave(context);}
    /** The concept's three restrained light pools, drawn at screen resolution. */
    static final class Aurora extends View {
        final Paint p=new Paint(3);private int mode;
        void setMode(int value){if(mode!=value){mode=value;invalidate();}}
        Aurora(Context c){super(c);setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);}
        private void glow(Canvas c,float x,float y,float radius,int color){
            p.setShader(new RadialGradient(x,y,radius,new int[]{color,color&0x00ffffff},new float[]{0f,1f},Shader.TileMode.CLAMP));c.drawPaint(p);p.setShader(null);
        }
        @Override protected void onDraw(Canvas c){
            c.drawColor(BG);float w=getWidth(),h=getHeight();
            if(w<=0||h<=0)return;
            float m=Math.max(w,h);
            if(mode==2){
                glow(c,w*.16f,h*.18f,m*.49f,0xff174b40);
                glow(c,w*.87f,h*.63f,m*.48f,0xc6223b74);
                glow(c,w*.05f,h*.97f,m*.4f,0xa31c4d48);
            }else if(mode==1){
                glow(c,w*.52f,h*.31f,m*.49f,0xff263c7a);
                glow(c,w*.61f,h*.7f,m*.34f,0x9b44245d);
            }else{
                glow(c,w*.16f,h*.12f,m*.55f,0xff1d356b);
                glow(c,w*.92f,h*.66f,m*.46f,0xd143225a);
                glow(c,w*.05f,h*.96f,m*.39f,0xb51c4d48);
            }
        }
    }
    /** Watch illustration uses the project's original Seed texture; no screenshot or mock telemetry. */
    static final class WatchFace extends View{
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
        final Bitmap seed;final boolean orbit,animated,verified;final Typeface font;
        WatchFace(Context c,boolean orbit,boolean animated,boolean verified,Typeface font){
            super(c);this.orbit=orbit;this.animated=animated;this.verified=verified;this.font=font;
            seed=BitmapFactory.decodeResource(getResources(),R.drawable.rios_seed);
            setContentDescription("RiOS Watch illustration");setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        }
        void ink(int color){p.setShader(null);p.setStyle(Paint.Style.FILL);p.setColor(color);}
        void type(Canvas c,String s,float y,float sz,int col,int weight){
            ink(col);p.setTypeface(Typeface.create(font,weight,false));p.setTextAlign(Paint.Align.CENTER);p.setTextSize(sz);c.drawText(s,0,y,p);
        }
        @Override protected void onDraw(Canvas c){
            super.onDraw(c);c.save();float scale=Math.min(getWidth(),getHeight())/(orbit?330f:210f);c.translate(getWidth()/2f,getHeight()/2f);c.scale(scale,scale);
            if(orbit){
                ink(0xff304879);p.setShader(new RadialGradient(0,0,168,new int[]{0x88405ec0,0x26374d8f,0x00304c7e},null,Shader.TileMode.CLAMP));c.drawCircle(0,0,170,p);p.setShader(null);
                p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(.8f);
                for(int r:new int[]{106,120,136,155}){p.setColor(0x334f70ab);c.drawCircle(0,0,r,p);}
                if(animated){
                    p.setStrokeWidth(2.4f);p.setStrokeCap(Paint.Cap.ROUND);p.setShader(new SweepGradient(0,0,new int[]{0x99a8c7fa,0xffcdb5ff,0xffa8c7fa,0x609ac8eb},null));
                    float a=(SystemClock.elapsedRealtime()%3600)/10f-90;c.drawArc(-107,-107,107,107,a,154,false,p);p.setShader(null);
                }
            }
            ink(0xff30384a);c.drawCircle(0,0,96,p);
            p.setShader(new LinearGradient(-74,-80,80,83,new int[]{0xffe6e9f2,0xff929db0,0xff4c576d,0xffc6ceda},new float[]{0,.25f,.53f,1},Shader.TileMode.CLAMP));c.drawCircle(0,0,94,p);
            ink(0xff10121b);c.drawCircle(0,0,88,p);
            ink(0xff000104);c.drawCircle(0,0,83,p);
            type(c,new SimpleDateFormat("HH:mm",Locale.US).format(new Date()),-67,8,0xfff4f4f4,550);
            if(seed!=null){ink(Color.WHITE);c.drawBitmap(seed,null,new RectF(-34,-58,34,10),p);}
            ink(0xff171923);c.drawRoundRect(new RectF(-10,-25,-6,-16),2,2,p);c.drawRoundRect(new RectF(6,-25,10,-16),2,2,p);
            type(c,"Ready",28,13,Color.WHITE,600);type(c,"Hold the crown and talk to RiOS",40,4.7f,0xffb0b1bc,400);
            for(int j=-1;j<=1;j++){ink(j==0?BLUE:0xff23242a);c.drawCircle(j*36,58,j==0?13:11,p);
                p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1.2f);p.setStrokeCap(Paint.Cap.ROUND);p.setColor(j==0?0xff192335:0xffa1a1a8);
                if(j==0){c.drawRoundRect(-3,52,3,59,3,3,p);c.drawArc(-5,53,5,63,0,180,false,p);c.drawLine(0,63,0,66,p);}
                else if(j<0){for(int y=54;y<=62;y+=4)c.drawLine(-40,y,-32,y,p);}
                else{for(int x=33;x<=39;x+=5)for(int y=55;y<=61;y+=5)c.drawCircle(x,y,1,p);}
            }
            if(verified&&orbit){ink(0xff071112);c.drawCircle(76,76,23,p);ink(MINT);c.drawCircle(76,76,20,p);p.setColor(0xff193b31);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2.5f);p.setStrokeCap(Paint.Cap.ROUND);Path check=new Path();check.moveTo(67,76);check.lineTo(73,82);check.lineTo(85,70);c.drawPath(check,p);}
            c.restore();if(animated&&isShown())postInvalidateDelayed(32);
        }
    }
    private static final class Wave extends View{
        final Paint p=new Paint(3);Wave(Context c){super(c);setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);}
        @Override protected void onDraw(Canvas c){float w=getWidth(),h=getHeight();if(w<=0)return;p.setColor(0xffb9ccf5);p.setStrokeWidth(getResources().getDisplayMetrics().density*1.6f);p.setStyle(Paint.Style.STROKE);p.setStrokeCap(Paint.Cap.ROUND);Path line=new Path();for(int x=0;x<=w*.72f;x++){float y=h*.5f+(float)Math.sin(x/w*Math.PI*18)*h*.16f;if(x==0)line.moveTo(x,y);else line.lineTo(x,y);}c.drawPath(line,p);p.setColor(0x558a93b0);c.drawLine(w*.76f,h*.5f,w,h*.5f,p);}
    }
    private static final class Icon extends View{
        final String kind;final int color;final Paint p=new Paint(3);
        Icon(Context c,String k,int col){super(c);kind=k;color=col;setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);}
        void line(Canvas c,float x,float y,float x2,float y2){c.drawLine(x,y,x2,y2,p);}
        @Override protected void onDraw(Canvas c){
            c.save();float s=Math.min(getWidth(),getHeight())/24f;c.translate((getWidth()-24*s)/2,(getHeight()-24*s)/2);c.scale(s,s);
            p.setStrokeWidth(1.6f);p.setColor(color);p.setStyle(Paint.Style.STROKE);p.setStrokeCap(Paint.Cap.ROUND);p.setStrokeJoin(Paint.Join.ROUND);
            Path a=new Path();
            switch(kind){
                case "person":c.drawCircle(12,8,4,p);c.drawArc(4,13,20,24,180,180,false,p);break;
                case "list":c.drawRoundRect(5,3,19,21,3,3,p);for(int y=8;y<=16;y+=4){line(c,8,y,9,y);line(c,12,y,16,y);}break;
                case "folder":a.moveTo(3,6);a.lineTo(9,6);a.lineTo(11,8);a.lineTo(21,8);a.lineTo(21,19);a.lineTo(3,19);a.close();c.drawPath(a,p);break;
                case "watch":c.drawCircle(12,12,7,p);line(c,9,2,15,2);line(c,9,22,15,22);line(c,12,12,12,8);line(c,12,12,15,13);break;
                case "home":a.moveTo(3,10);a.lineTo(12,3);a.lineTo(21,10);a.lineTo(21,20);a.lineTo(15,20);a.lineTo(15,14);a.lineTo(9,14);a.lineTo(9,20);a.lineTo(3,20);a.close();c.drawPath(a,p);break;
                case "bell":a.moveTo(5,17);a.lineTo(7,13);a.lineTo(7,9);a.quadTo(7,4,12,4);a.quadTo(17,4,17,9);a.lineTo(17,13);a.lineTo(19,17);a.close();c.drawPath(a,p);c.drawArc(10,17,14,21,0,180,false,p);break;
                case "music":line(c,10,17,10,5);line(c,10,5,19,3);line(c,19,3,19,14);c.drawOval(4,15,10,20,p);c.drawOval(13,12,19,17,p);break;
                case "shield":a.moveTo(12,3);a.lineTo(20,6);a.lineTo(20,12);a.quadTo(19,18,12,21);a.quadTo(5,18,4,12);a.lineTo(4,6);a.close();c.drawPath(a,p);line(c,8,12,11,15);line(c,11,15,16,9);break;
                case "call":a.moveTo(5,4);a.lineTo(8,3);a.lineTo(11,8);a.lineTo(8,11);a.quadTo(11,16,15,17);a.lineTo(18,14);a.lineTo(22,17);a.lineTo(21,20);a.quadTo(15,23,8,16);a.quadTo(2,9,5,4);c.drawPath(a,p);break;
                case "lock":c.drawRoundRect(5,11,19,21,3,3,p);c.drawArc(8,3,16,13,180,180,false,p);line(c,12,15,12,17);break;
                case "sliders":line(c,3,7,21,7);line(c,3,17,21,17);p.setStyle(Paint.Style.FILL);c.drawCircle(9,7,2.4f,p);c.drawCircle(15,17,2.4f,p);break;
                case "back":line(c,15,5,8,12);line(c,8,12,15,19);break;
                case "chevron":line(c,9,5,16,12);line(c,16,12,9,19);break;
                case "gateway":c.drawRoundRect(4,4,20,10,2,2,p);c.drawRoundRect(4,14,20,20,2,2,p);line(c,8,7,10,7);line(c,8,17,10,17);break;
                case "key":c.drawCircle(8,8,5,p);line(c,12,12,20,20);line(c,16,16,19,13);break;
                case "spark":a.moveTo(12,2);a.quadTo(13,10,22,12);a.quadTo(13,13,12,22);a.quadTo(10,13,2,12);a.quadTo(10,10,12,2);c.drawPath(a,p);break;
                case "refresh":c.drawArc(4,4,20,20,-90,300,false,p);line(c,20,5,20,11);line(c,20,11,14,11);break;
                case "eye":a.moveTo(2,12);a.quadTo(12,0,22,12);a.quadTo(12,24,2,12);c.drawPath(a,p);c.drawCircle(12,12,3,p);break;
                default:c.drawCircle(12,12,7,p);line(c,8,12,11,15);line(c,11,15,16,9);
            }
            c.restore();
        }
    }
}
