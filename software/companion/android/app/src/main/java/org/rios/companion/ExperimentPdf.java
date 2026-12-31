package org.rios.companion;

import android.graphics.*;
import android.graphics.pdf.PdfDocument;
import android.media.ExifInterface;
import java.io.*;
import java.util.*;

/** A local, native PDF renderer. Text is laid out in measured lines; photos are bounded and
 * oriented according to EXIF. The PDF contains supplied values only, not inferred readings. */
final class ExperimentPdf {
    private static final int WIDTH=595, HEIGHT=842, MARGIN=48;
    private static final float BOTTOM=780;
    private final PdfDocument doc = new PdfDocument();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private PdfDocument.Page page;
    private Canvas canvas;
    private int pageNo;
    private float y;
    private final String taskId;
    private ExperimentPdf(String taskId){this.taskId=taskId;}
    static void write(LocalCompanionStore store,LocalCompanionStore.Task task,List<LocalCompanionStore.FileEntry> files,int version,File destination)throws IOException{
        ExperimentPdf pdf=new ExperimentPdf(task.id);
        try{
            pdf.nextPage();
            pdf.text("实验记录",25,true,0xff172844);
            pdf.text("版本 "+version+"  ·  "+new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm",Locale.ROOT).format(new Date()),11,false,0xff657286);
            pdf.y+=16;
            pdf.field("实验名称",task.name);pdf.field("量程",task.range);pdf.field("读数",task.reading);pdf.field("单位",task.unit);pdf.field("备注",task.notes);
            pdf.y+=12;pdf.text("数据由用户记录，缺失项目待核对。",12,false,0xff657286);
            for(LocalCompanionStore.FileEntry f:files){
                if(f.version>0&&f.sourceTaskId.equals(task.id))continue;
                pdf.y+=12;pdf.text("附件："+f.name,12,true,0xff172844);
                File path=store.privateFile(f.id);
                if(!path.isFile()){pdf.text("附件不可用 · 待核对",12,false,0xffa4601c);continue;}
                if(f.mime.startsWith("image/")){
                    Bitmap bitmap=null;
                    try{
                        bitmap=decode(path);
                        if(bitmap==null){pdf.text("图像无法解码 · 待核对",12,false,0xffa4601c);continue;}
                        float scale=Math.min((WIDTH-2f*MARGIN)/bitmap.getWidth(), 620f/bitmap.getHeight());
                        float w=bitmap.getWidth()*scale,h=bitmap.getHeight()*scale;
                        pdf.ensure(h+18);
                        pdf.canvas.drawBitmap(bitmap,null,new RectF(MARGIN,pdf.y,MARGIN+w,pdf.y+h),pdf.paint);pdf.y+=h+18;
                    }catch(IOException|RuntimeException e){pdf.text("图像无法预览 · 待核对",12,false,0xffa4601c);}
                    finally{if(bitmap!=null)bitmap.recycle();}
                }else{pdf.text("保留于文件库，未嵌入此 PDF。",11,false,0xff657286);}
            }
            pdf.finishPage();
            try(FileOutputStream out=new FileOutputStream(destination)){pdf.doc.writeTo(out);out.getFD().sync();}
        }finally{if(pdf.page!=null)pdf.finishPage();pdf.doc.close();}
    }
    private void nextPage(){
        if(page!=null)finishPage();
        page=doc.startPage(new PdfDocument.PageInfo.Builder(WIDTH,HEIGHT,++pageNo).create());
        canvas=page.getCanvas();canvas.drawColor(Color.WHITE);
        y=MARGIN;
    }
    private void finishPage(){
        if(page==null)return;
        paint.setTypeface(Typeface.create("sans-serif",Typeface.NORMAL));paint.setTextSize(9);paint.setColor(0xff657286);
        canvas.drawText("RiOS Connect  ·  "+taskId.substring(0,8)+"  ·  第 "+pageNo+" 页",MARGIN,HEIGHT-32,paint);
        doc.finishPage(page);page=null;
    }
    private void ensure(float need){if(y+need>BOTTOM)nextPage();}
    private void field(String label,String value){
        ensure(48);text(label,11,true,0xff657286);text(value==null||value.isBlank()?"待核对":value,15,false,value==null||value.isBlank()?0xffa4601c:0xff15243b);y+=10;
    }
    private void text(String content,int size,boolean bold,int color){
        String[] paragraphs=content.replace("\r","").split("\n",-1);
        for(String paragraph:paragraphs){
            if(paragraph.isEmpty()){ensure(size*1.5f);y+=size*1.5f;continue;}
            for(int start=0;start<paragraph.length();){
                ensure(size*1.5f);
                paint.setTypeface(Typeface.create("sans-serif",bold?Typeface.BOLD:Typeface.NORMAL));paint.setTextSize(size);paint.setColor(color);
                int count=paint.breakText(paragraph,start,paragraph.length(),true,WIDTH-2*MARGIN,null);
                if(count<=0)count=Character.charCount(paragraph.codePointAt(start));
                int end=Math.min(start+count,paragraph.length());
                if(end<paragraph.length()&&Character.isHighSurrogate(paragraph.charAt(end-1)))end--;
                if(end==start)end=start+Character.charCount(paragraph.codePointAt(start));
                canvas.drawText(paragraph,start,end,MARGIN,y+size,paint);y+=size*1.5f;start=end;
            }
        }
    }
    private static Bitmap decode(File path)throws IOException{
        BitmapFactory.Options opts=new BitmapFactory.Options();opts.inJustDecodeBounds=true;BitmapFactory.decodeFile(path.getPath(),opts);
        if(opts.outWidth<=0||opts.outHeight<=0)return null;
        int sample=1;while((long)opts.outWidth/sample* (opts.outHeight/sample)>2_000_000L||Math.max(opts.outWidth,opts.outHeight)/sample>1600)sample*=2;
        opts.inJustDecodeBounds=false;opts.inSampleSize=sample;Bitmap source=BitmapFactory.decodeFile(path.getPath(),opts);if(source==null)return null;
        int orientation=ExifInterface.ORIENTATION_NORMAL;
        try{orientation=new ExifInterface(path.getPath()).getAttributeInt(ExifInterface.TAG_ORIENTATION,ExifInterface.ORIENTATION_NORMAL);}catch(IOException ignored){}
        Matrix m=new Matrix();
        switch(orientation){
            case ExifInterface.ORIENTATION_FLIP_HORIZONTAL:m.setScale(-1,1);break;
            case ExifInterface.ORIENTATION_ROTATE_180:m.setRotate(180);break;
            case ExifInterface.ORIENTATION_FLIP_VERTICAL:m.setScale(1,-1);break;
            case ExifInterface.ORIENTATION_TRANSPOSE:m.setValues(new float[]{0,1,0,1,0,0,0,0,1});break;
            case ExifInterface.ORIENTATION_ROTATE_90:m.setRotate(90);break;
            case ExifInterface.ORIENTATION_TRANSVERSE:m.setValues(new float[]{0,-1,0,-1,0,0,0,0,1});break;
            case ExifInterface.ORIENTATION_ROTATE_270:m.setRotate(270);break;
            default:return source;
        }
        Bitmap oriented=Bitmap.createBitmap(source,0,0,source.getWidth(),source.getHeight(),m,true);if(oriented!=source)source.recycle();return oriented;
    }
}
