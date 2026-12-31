package org.rios.companion;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.graphics.pdf.PdfRenderer;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.text.*;
import android.view.*;
import android.widget.*;
import java.util.*;
import java.io.*;

/** Durable phone-only task, experiment and file screens. UI never fabricates remote execution. */
final class TaskFilePages {
    final MainActivity a;final GlassUi ui;final LocalCompanionStore db;
    int taskFilter=0,fileFilter=0;String taskSearch="",fileSearch="";
    TaskFilePages(MainActivity a){this.a=a;ui=a.ui;db=a.store;}
    String tr(String c,String e){return a.tr(c,e);}
    String state(LocalCompanionStore.Task t){
        if(t.id.equals(a.runningTask))return tr("正在生成 PDF","Generating PDF");
        switch(t.state){case "awaiting_material":return tr("待补材料","Needs material");case "completed":return t.source.equals("watch_experiment")&&db.experimentReceiptPending(t.id)?tr("手机已完成 · 腕上待确认","Phone complete · Watch ACK pending"):tr("已完成","Completed");case "cancelled":return tr("已取消","Cancelled");case "shelved":return tr("已搁置","Shelved");default:return tr("草稿 · 尚未执行","Draft · not running");}
    }
    void filters(LinearLayout p,String[] labels,int selected,java.util.function.IntConsumer change){
        LinearLayout row=ui.row();row.setPadding(ui.dp(4),ui.dp(4),ui.dp(4),ui.dp(4));row.setBackground(ui.glassPill(22));ui.add(p,row,-2,18);
        for(int i=0;i<labels.length;i++){final int index=i;TextView v=ui.text(labels[i],13,GlassUi.INK,500);v.setGravity(Gravity.CENTER);v.setMinHeight(ui.dp(40));if(selected==i)v.setBackground(ui.solid(0x736780a4,20));v.setOnClickListener(w->change.accept(index));v.setFocusable(true);row.addView(v,new LinearLayout.LayoutParams(0,-2,1));}
    }
    void watch(EditText e,java.util.function.Consumer<String> c){e.addTextChangedListener(new TextWatcher(){public void beforeTextChanged(CharSequence s,int x,int y,int z){}public void onTextChanged(CharSequence s,int x,int y,int z){c.accept(s.toString());}public void afterTextChanged(Editable d){}});}
    boolean match(String hay,String needle){return hay.toLowerCase(Locale.ROOT).contains(needle.toLowerCase(Locale.ROOT));}
    void tasks(){
        a.header(tr("任务","Tasks"),tr("你的工作，随时接续","Pick up where you left off"),false);
        filters(a.body,new String[]{tr("待我处理","To do"),tr("进行中","Running"),tr("已结束","Done")},taskFilter,i->{taskFilter=i;a.show();});
        EditText search=ui.field(a.body,tr("查找","Search"),tr("任务、项目、设备","Task, project, device"),false,12);search.setText(taskSearch);
        LinearLayout list=ui.column();ui.add(a.body,list,-2,10);Runnable refresh=()->{
            list.removeAllViews();int count=0;
            for(LocalCompanionStore.Task t:db.listTasks()){
                boolean running=t.id.equals(a.runningTask),ended=Set.of("completed","cancelled").contains(t.state);
                if(taskFilter==1?!running:taskFilter==2?!ended||running:ended||running)continue;
                if(!match(t.title+" "+t.project+" "+t.instruction+" "+t.source+" "+tr("手机 手表","Phone Watch"),taskSearch))continue;
                LinearLayout c=ui.card(list,16,10);ui.eyebrow(c,state(t),running?GlassUi.BLUE:ended?GlassUi.MINT:GlassUi.LILAC,0);ui.label(c,t.title,20,GlassUi.INK,500,7);ui.label(c,(t.source.startsWith("watch")?tr("手表发起","From watch"):tr("手机发起","From phone"))+(t.project.isEmpty()?"":"  ·  "+t.project),13,GlassUi.MUTED,400,7);c.setOnClickListener(v->a.openTask(t.id));c.setFocusable(true);count++;
            }
            if(count==0)ui.centered(list,tr("这里暂时没有任务","No tasks here yet"),15,GlassUi.MUTED,400,32);
        };watch(search,s->{taskSearch=s;refresh.run();});refresh.run();
        ui.button(a.body,tr("新建实验记录","New experiment"),true,()->a.openTask(db.createExperiment(tr("实验记录","Experiment")).id),18);
    }
    void task(String id){
        LocalCompanionStore.Task t=db.getTask(id);if(t==null){a.header(tr("任务不可用","Task unavailable"),"",true);return;}
        a.header(t.title,state(t),true);
        LinearLayout meta=ui.card(a.body,16,15);ui.eyebrow(meta,tr("原始指令","ORIGINAL REQUEST"),GlassUi.BLUE,0);ui.label(meta,t.instruction.isEmpty()?tr("无文字指令","No text instruction"):t.instruction,16,GlassUi.INK,450,9);
        ui.label(meta,tr("执行端：手机本地","Execution: this phone")+"  ·  "+(t.source.startsWith("watch")?tr("手表发起","Watch origin"):tr("手机发起","Phone origin")),12,GlassUi.MUTED,400,10);
        EditText project=field(meta,tr("项目","Project"),t.project,10);
        if(t.source.contains("experiment")){
            LinearLayout form=ui.card(a.body,16,16);ui.eyebrow(form,tr("实验数据","EXPERIMENT"),GlassUi.BLUE,0);
            EditText name=field(form,tr("实验名称","Experiment name"),t.name,12),range=field(form,tr("量程","Range"),t.range,12),reading=field(form,tr("读数","Reading"),t.reading,12),unit=field(form,tr("单位","Unit"),t.unit,12),notes=field(form,tr("备注","Notes"),t.notes,12);
            notes.setSingleLine(false);notes.setMinLines(2);
            java.util.function.BooleanSupplier save=()->{try{db.setTaskProject(id,project.getText().toString());db.updateExperiment(id,name.getText().toString(),range.getText().toString(),reading.getText().toString(),unit.getText().toString(),notes.getText().toString());return true;}catch(Exception e){a.error(e);return false;}};
            LinearLayout photos=ui.row();ui.add(form,photos,-2,12);a.small(photos,tr("拍一张照片","Take photo"),()->{if(save.getAsBoolean())a.capture(id);});a.small(photos,tr("选择附件","Attach file"),()->{if(save.getAsBoolean())a.pick(id);});
            ui.button(form,tr("保存记录","Save record"),false,()->{if(save.getAsBoolean())a.note(tr("已保存在手机","Saved on phone"));},6);
            Button pdf=ui.button(form,tr("生成 PDF 新版本","Generate PDF revision"),true,()->{
                if(!a.runningTask.isEmpty()||!save.getAsBoolean())return;a.runningTask=id;a.show();
                a.io.execute(()->{try{LocalCompanionStore.FileEntry f=db.generateExperimentPdf(id);a.runOnUiThread(()->{a.runningTask="";a.sync();a.openFile(f.id);});}catch(Exception e){a.runOnUiThread(()->{a.runningTask="";a.show();a.error(e);});}});
            },10);pdf.setEnabled(a.runningTask.isEmpty()&&!"cancelled".equals(t.state));ui.label(form,tr("缺失读数保留为待核对，不自动识别。","Missing values stay unverified. No automatic recognition."),12,GlassUi.MUTED,400,9);
        }else{ui.button(meta,tr("保存项目","Save project"),false,()->{try{db.setTaskProject(id,project.getText().toString());a.note(tr("已保存","Saved"));}catch(Exception e){a.error(e);}},8);ui.button(meta,tr("添加附件","Add attachment"),false,()->a.pick(id),8);}
        LinearLayout files=ui.card(a.body,16,16);ui.eyebrow(files,tr("材料与成果","MATERIALS & RESULTS"),GlassUi.BLUE,0);
        List<LocalCompanionStore.FileEntry> entries=db.taskFiles(id);if(entries.isEmpty())ui.label(files,tr("尚无文件","No files yet"),14,GlassUi.MUTED,400,10);
        for(LocalCompanionStore.FileEntry f:entries)ui.rowLink(files,"folder",f.name,f.version>0?"v"+f.version:"",()->a.openFile(f.id));
        ui.button(a.body,tr("钉到手表","Pin to watch"),false,()->a.watch.cardFromTask(t),12);
        if(!"cancelled".equals(t.state)&&!t.id.equals(a.runningTask)){
            ui.button(a.body,tr("暂时搁置","Set aside"),false,()->{db.setTaskState(id,"shelved");a.detail="";a.show();},10);
            ui.button(a.body,tr("取消本地任务","Cancel local task"),false,true,()->new AlertDialog.Builder(a).setTitle(tr("取消此任务？","Cancel this task?")).setMessage(tr("已保存的文件不会删除。","Saved files will remain.")).setPositiveButton(tr("取消任务","Cancel task"),(d,w)->{db.setTaskState(id,"cancelled");a.show();}).setNegativeButton(tr("返回","Back"),null).show(),8);
        }
        if("shelved".equals(t.state)||"cancelled".equals(t.state))ui.button(a.body,tr("继续修改","Resume editing"),false,()->{db.setTaskState(id,t.source.contains("experiment")?"awaiting_material":"draft");a.show();},12);
    }
    EditText field(LinearLayout p,String title,String value,int top){EditText e=ui.field(p,title,tr("可留空","Optional"),false,top);e.setText(value);return e;}
    void files(){
        a.header(tr("文件","Files"),tr("材料和成果都在这里","Your materials and results"),false);
        filters(a.body,new String[]{tr("最近","Recent"),tr("收藏","Starred"),tr("已下载","On phone")},fileFilter,i->{fileFilter=i;a.show();});
        EditText search=ui.field(a.body,tr("查找","Search"),tr("文件名、项目","Name, project"),false,12);search.setText(fileSearch);
        LinearLayout list=ui.column();ui.add(a.body,list,-2,10);Runnable refresh=()->{
            list.removeAllViews();int n=0;
            for(LocalCompanionStore.FileEntry f:db.listFiles()){
                LocalCompanionStore.Task t=db.getTask(f.sourceTaskId);if(fileFilter==1&&!f.favorite||!match(f.name+" "+(t==null?"":t.project),fileSearch))continue;
                LinearLayout c=ui.card(list,16,10);ui.rowLink(c,"folder",f.name,f.version>0?"v"+f.version:"",()->a.openFile(f.id));ui.label(c,(db.privateFile(f.id).isFile()?tr("手机本地","On this phone"):tr("文件不可用","Unavailable"))+"  ·  "+Math.max(1,f.size/1024)+" KB",12,GlassUi.MUTED,400,2);n++;
            }
            if(n==0)ui.centered(list,tr("还没有文件","No files yet"),15,GlassUi.MUTED,400,35);
        };watch(search,s->{fileSearch=s;refresh.run();});refresh.run();
        ui.button(a.body,tr("导入文件","Import file"),true,()->a.chooseTask(tr("选择所属任务","Choose task"),a::pick),18);
    }
    void file(String id){
        LocalCompanionStore.FileEntry f=db.getFile(id);
        if(f==null){a.header(tr("文件不可用","File unavailable"),"",true);return;}
        boolean available=db.privateFile(id).isFile();a.header(f.name,available?tr("手机本地","On this phone"):tr("不可用","Unavailable"),true);
        if(f.version>0)ui.label(a.body,tr("版本 ","Revision ")+f.version,14,GlassUi.BLUE,500,12);
        if(available){LinearLayout preview=ui.card(a.body,10,16);
            try{
                if("application/pdf".equals(f.mime))pdfPreview(preview,f);
                else if(f.mime.startsWith("image/")){Bitmap b=ImageDecoder.decodeBitmap(ImageDecoder.createSource(db.privateFile(id)),(decoder,info,source)->{int size=Math.max(info.getSize().getWidth(),info.getSize().getHeight());if(size>1600)decoder.setTargetSampleSize((size+1599)/1600);});ImageView v=new ImageView(a);v.setImageBitmap(b);v.setAdjustViewBounds(true);ui.add(preview,v,-2,0);}
                else if(f.mime.startsWith("text/")){try(InputStream in=new FileInputStream(db.privateFile(id))){byte[] b=in.readNBytes(65536);ui.label(preview,new String(b,java.nio.charset.StandardCharsets.UTF_8),15,GlassUi.INK,400,0);if(f.size>65536)ui.label(preview,tr("预览已截断，导出查看完整内容","Preview truncated; export for full file"),12,GlassUi.MUTED,400,8);}}
                else ui.label(preview,tr("此格式需使用系统应用打开。","Open this format in a compatible app."),14,GlassUi.MUTED,400,8);
            }catch(Exception e){ui.label(preview,tr("无法预览此文件","Preview unavailable"),14,GlassUi.RED,400,8);}
            ui.button(a.body,tr("另存到设备","Save to device"),true,()->a.export(f),14);
            ui.button(a.body,tr("系统分享","Share"),false,()->{Intent i=new Intent(Intent.ACTION_SEND).setType(f.mime).putExtra(Intent.EXTRA_STREAM,db.shareUri(id)).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);i.setClipData(ClipData.newRawUri(f.name,db.shareUri(id)));a.startActivity(Intent.createChooser(i,tr("分享文件","Share file")));},8);
            ui.button(a.body,tr("用其他应用打开","Open with app"),false,()->{try{a.startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(db.shareUri(id),f.mime).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));}catch(ActivityNotFoundException e){a.note(tr("没有兼容应用","No compatible app"));}},8);
            ui.button(a.body,f.favorite?tr("取消收藏","Unstar"):tr("收藏","Star"),false,()->{db.favoriteFile(id,!f.favorite);a.show();},8);
            ui.button(a.body,tr("追加到任务","Add to task"),false,()->a.chooseTask(tr("选择目标任务","Choose task"),task->{db.addFileToTask(id,task);a.openTask(task);}),8);
            ui.button(a.body,tr("钉到手表","Pin to watch"),false,()->a.watch.card(null,id),8);
        }
        ui.button(a.body,tr("返回原任务","Back to source task"),false,()->a.openTask(f.sourceTaskId),8);
        if(f.version>0){LinearLayout versions=ui.card(a.body,16,16);ui.eyebrow(versions,tr("历史版本","REVISIONS"),GlassUi.BLUE,0);for(LocalCompanionStore.FileEntry other:db.taskFiles(f.sourceTaskId))if(other.version>0&&other.sourceTaskId.equals(f.sourceTaskId))ui.rowLink(versions,"folder",other.name,"v"+other.version,()->a.openFile(other.id));}
    }
    void pdfPreview(LinearLayout p,LocalCompanionStore.FileEntry f)throws IOException{
        ImageView image=new ImageView(a);image.setAdjustViewBounds(true);ui.add(p,image,-2,0);
        TextView count=ui.centered(p,"",12,GlassUi.MUTED,450,8);int[] page={0},pages={0};
        Runnable draw=()->{try(ParcelFileDescriptor fd=ParcelFileDescriptor.open(db.privateFile(f.id),ParcelFileDescriptor.MODE_READ_ONLY);PdfRenderer renderer=new PdfRenderer(fd)){
            pages[0]=renderer.getPageCount();page[0]=Math.max(0,Math.min(pages[0]-1,page[0]));try(PdfRenderer.Page pg=renderer.openPage(page[0])){
                int w=900;Bitmap b=Bitmap.createBitmap(w,Math.max(1,Math.min(2200,w*pg.getHeight()/pg.getWidth())),Bitmap.Config.ARGB_8888);b.eraseColor(Color.WHITE);pg.render(b,null,null,PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);image.setImageBitmap(b);}
            count.setText((page[0]+1)+" / "+pages[0]);
        }catch(Exception e){a.error(e);}};
        draw.run();LinearLayout bar=ui.row();ui.add(p,bar,-2,2);a.small(bar,tr("上一页","Previous"),()->{if(page[0]>0){page[0]--;draw.run();}});a.small(bar,tr("下一页","Next"),()->{if(page[0]+1<pages[0]){page[0]++;draw.run();}});
    }
}
