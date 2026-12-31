package org.rios.companion;

import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.database.sqlite.SQLiteOpenHelper;
import android.net.Uri;
import android.provider.OpenableColumns;
import org.json.*;
import java.io.*;
import java.util.*;

/** Private, durable phone-only records. A successful DB transaction precedes any BLE acknowledgement. */
final class LocalCompanionStore extends SQLiteOpenHelper {
    static final long MAX_FILE_BYTES=32L*1024*1024;
    private final Context context;
    private final File directory;
    LocalCompanionStore(Context c) {this(c,"rios-local-v1.db","local_documents");}
    // Test harness passes a unique isolated DB and directory.
    LocalCompanionStore(Context c,String databaseName,String directoryName) {
        super(c.getApplicationContext(), databaseName, null, 2);
        context=c.getApplicationContext();
        directory=new File(context.getFilesDir(),directoryName);
        if(!directory.isDirectory()&&!directory.mkdirs()) throw new IllegalStateException("File store unavailable");
    }
    @Override public void onConfigure(SQLiteDatabase db){db.setForeignKeyConstraintsEnabled(true);}
    @Override public void onCreate(SQLiteDatabase db){
        db.execSQL("CREATE TABLE task(id TEXT PRIMARY KEY,title TEXT NOT NULL,instruction TEXT NOT NULL,source TEXT NOT NULL,state TEXT NOT NULL,project TEXT NOT NULL DEFAULT '',name TEXT NOT NULL DEFAULT '',range_value TEXT NOT NULL DEFAULT '',reading TEXT NOT NULL DEFAULT '',unit TEXT NOT NULL DEFAULT '',notes TEXT NOT NULL DEFAULT '',updated INTEGER NOT NULL)");
        db.execSQL("CREATE TABLE file(id TEXT PRIMARY KEY,source_task TEXT NOT NULL REFERENCES task(id),name TEXT NOT NULL,mime TEXT NOT NULL,size INTEGER NOT NULL,version INTEGER NOT NULL,favorite INTEGER NOT NULL DEFAULT 0,created INTEGER NOT NULL)");
        db.execSQL("CREATE TABLE attachment(task_id TEXT NOT NULL REFERENCES task(id),file_id TEXT NOT NULL REFERENCES file(id),PRIMARY KEY(task_id,file_id))");
        db.execSQL("CREATE TABLE sync(kind TEXT NOT NULL,id TEXT NOT NULL,version INTEGER NOT NULL,acked INTEGER NOT NULL DEFAULT 0,deleted INTEGER NOT NULL DEFAULT 0,title TEXT NOT NULL DEFAULT '',lines TEXT NOT NULL DEFAULT '[]',position INTEGER NOT NULL DEFAULT 0,expires INTEGER NOT NULL DEFAULT 0,source_file TEXT, pending_fields INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(kind,id))");
        createReminderTable(db);
    }
    private static void createReminderTable(SQLiteDatabase db){db.execSQL("CREATE TABLE phone_reminder(id TEXT PRIMARY KEY,title TEXT NOT NULL,due INTEGER NOT NULL,version INTEGER NOT NULL)");}
    @Override public void onUpgrade(SQLiteDatabase db,int oldVersion,int newVersion){
        if(oldVersion==1&&newVersion==2){createReminderTable(db);db.execSQL("INSERT INTO phone_reminder SELECT id,title,expires,version FROM sync WHERE kind='reminder' AND deleted=0");return;}
        throw new IllegalStateException("Unsupported local DB migration");
    }
    static String newId(){return UUID.randomUUID().toString().replace("-","");}
    static String checkId(String id){if(id==null||!id.matches("[0-9a-f]{32}"))throw new IllegalArgumentException("Invalid id");return id;}
    static String safe(String s){return s==null?"":s;}
    static String bounded(String s,int max){s=safe(s); if(s.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>max)throw new IllegalArgumentException("Text exceeds byte limit");return s;}
    private static long now(){return System.currentTimeMillis();}
    private static String str(Cursor c,String n){return c.getString(c.getColumnIndexOrThrow(n));}
    private static long num(Cursor c,String n){return c.getLong(c.getColumnIndexOrThrow(n));}
    static final class Task {
        public final String id,title,instruction,source,state,project,name,range,reading,unit,notes;
        public final long updated;
        Task(Cursor c){id=str(c,"id");title=str(c,"title");instruction=str(c,"instruction");source=str(c,"source");state=str(c,"state");project=str(c,"project");name=str(c,"name");range=str(c,"range_value");reading=str(c,"reading");unit=str(c,"unit");notes=str(c,"notes");updated=num(c,"updated");}
        public int pendingFields(){return (name.isBlank()?1:0)+(range.isBlank()?1:0)+(reading.isBlank()?1:0)+(unit.isBlank()?1:0)+(notes.isBlank()?1:0);}
    }
    static final class FileEntry {
        public final String id,sourceTaskId,name,mime; public final long size,created; public final int version;public final boolean favorite;
        FileEntry(Cursor c){id=str(c,"id");sourceTaskId=str(c,"source_task");name=str(c,"name");mime=str(c,"mime");size=num(c,"size");created=num(c,"created");version=(int)num(c,"version");favorite=num(c,"favorite")!=0;}
    }
    static final class Card {
        public final String id,title,sourceFileId; public final List<String> lines; public final int version,position;public final long expiresUtc;public final boolean synced;
        Card(Cursor c){id=str(c,"id");title=str(c,"title");sourceFileId=str(c,"source_file");version=(int)num(c,"version");position=(int)num(c,"position");expiresUtc=num(c,"expires");synced=num(c,"acked")==version;lines=readLines(str(c,"lines"));}
    }
    static final class PendingItem {
        public final String kind,id,op; public final int version; public final JSONObject data;
        PendingItem(String kind,String id,int v,String op,JSONObject data){this.kind=kind;this.id=id;this.version=v;this.op=op;this.data=data;}
    }
    static List<String> readLines(String json){try{JSONArray a=new JSONArray(json);List<String> r=new ArrayList<>();for(int i=0;i<a.length();i++)r.add(a.getString(i));return Collections.unmodifiableList(r);}catch(JSONException e){throw new IllegalStateException(e);}}
    private void insertTask(SQLiteDatabase db,String id,String title,String instruction,String source,String state){
        ContentValues v=new ContentValues();v.put("id",id);v.put("title",bounded(title,512));v.put("instruction",bounded(instruction,32768));v.put("source",safe(source));v.put("state",state);v.put("updated",now());db.insertOrThrow("task",null,v);
    }
    synchronized Task createTask(String title,String instruction,String source){String id=newId();insertTask(getWritableDatabase(),id,title,instruction,source,"draft");return getTask(id);}
    synchronized Task acceptExperiment(String taskId,String title){
        checkId(taskId);SQLiteDatabase db=getWritableDatabase();db.beginTransaction();
        try{Task t=getTask(taskId);if(t==null)insertTask(db,taskId,title,title,"watch_experiment","awaiting_material");else if(!"watch_experiment".equals(t.source))throw new IllegalArgumentException("Task identity collision");db.setTransactionSuccessful();}finally{db.endTransaction();}
        return getTask(taskId);
    }
    synchronized Task createExperiment(String title){String id=newId();insertTask(getWritableDatabase(),id,title,title,"phone_experiment","awaiting_material");return getTask(id);}
    Task getTask(String id){try(Cursor c=getReadableDatabase().query("task",null,"id=?",new String[]{checkId(id)},null,null,null)){return c.moveToFirst()?new Task(c):null;}}
    List<Task> listTasks(){List<Task> result=new ArrayList<>();try(Cursor c=getReadableDatabase().query("task",null,null,null,null,null,"updated DESC")){while(c.moveToNext())result.add(new Task(c));}return result;}
    synchronized Task updateExperiment(String id,String name,String range,String reading,String unit,String notes){
        Task t=getTask(id);if(t==null)throw new IllegalArgumentException("Missing task");
        ContentValues v=new ContentValues();v.put("name",bounded(name,1024));v.put("range_value",bounded(range,1024));v.put("reading",bounded(reading,4096));v.put("unit",bounded(unit,1024));v.put("notes",bounded(notes,32768));v.put("state","awaiting_material");v.put("updated",now());getWritableDatabase().update("task",v,"id=?",new String[]{id});return getTask(id);
    }
    synchronized void setTaskProject(String id,String project){ContentValues v=new ContentValues();v.put("project",bounded(project,512));v.put("updated",now());getWritableDatabase().update("task",v,"id=?",new String[]{checkId(id)});}
    synchronized void setTaskState(String id,String state){if(!Set.of("draft","awaiting_material","shelved","completed","cancelled").contains(state))throw new IllegalArgumentException("Unsupported local state");ContentValues v=new ContentValues();v.put("state",state);v.put("updated",now());getWritableDatabase().update("task",v,"id=?",new String[]{checkId(id)});}
    FileEntry getFile(String id){try(Cursor c=getReadableDatabase().query("file",null,"id=?",new String[]{checkId(id)},null,null,null)){return c.moveToFirst()?new FileEntry(c):null;}}
    List<FileEntry> listFiles(){return queryFiles("SELECT * FROM file ORDER BY created DESC",null);}
    List<FileEntry> taskFiles(String id){return queryFiles("SELECT file.* FROM file JOIN attachment ON file.id=attachment.file_id WHERE attachment.task_id=? ORDER BY file.created",new String[]{checkId(id)});}
    private List<FileEntry> queryFiles(String sql,String[] a){List<FileEntry> r=new ArrayList<>();try(Cursor c=getReadableDatabase().rawQuery(sql,a)){while(c.moveToNext())r.add(new FileEntry(c));}return r;}
    File privateFile(String id){return new File(directory,checkId(id));}
    private static long copy(InputStream in,OutputStream out,long limit)throws IOException{byte[] b=new byte[32768];long count=0;int n;while((n=in.read(b))!=-1){count+=n;if(count>limit)throw new IOException("File exceeds size limit");out.write(b,0,n);}return count;}
    synchronized FileEntry importAttachment(String taskId,Uri uri)throws IOException{
        if(getTask(taskId)==null)throw new IOException("Missing task");
        if(uri==null||!"content".equals(uri.getScheme()))throw new IOException("Select a content URI");
        String name="Attachment",mime=context.getContentResolver().getType(uri);
        try(Cursor c=context.getContentResolver().query(uri,new String[]{OpenableColumns.DISPLAY_NAME},null,null,null)){if(c!=null&&c.moveToFirst()&&!c.isNull(0))name=c.getString(0);}catch(RuntimeException ignored){}
        name=name.replaceAll("[\\\\/\\p{Cntrl}]","_");if(name.length()>180)name=name.substring(0,180);
        return copyIntoStore(taskId,name,mime==null?"application/octet-stream":mime,uri);
    }
    /** For an explicitly captured photo returned as Bitmap by the platform camera. The
     * UI should identify a thumbnail when that is all the camera supplied. */
    synchronized FileEntry importBitmap(String taskId,android.graphics.Bitmap image)throws IOException{
        if(getTask(taskId)==null||image==null||image.isRecycled())throw new IOException("Photo unavailable");
        if((long)image.getWidth()*image.getHeight()>16_000_000L)throw new IOException("Photo too large for bitmap import; select the original file instead");
        String id=newId();File dst=privateFile(id),temp=new File(directory,id+".tmp");boolean success=false;
        try{
            try(FileOutputStream out=new FileOutputStream(temp)){if(!image.compress(android.graphics.Bitmap.CompressFormat.PNG,100,out))throw new IOException("Photo encoding failed");out.getFD().sync();}
            if(temp.length()>MAX_FILE_BYTES||!temp.renameTo(dst))throw new IOException("Photo commit failed");
            recordFile(taskId,id,"Photo-"+now()+".png","image/png",dst.length(),0);success=true;return getFile(id);
        }finally{temp.delete();if(!success)dst.delete();}
    }
    synchronized FileEntry importText(String taskId,String title,String text)throws IOException{
        if(getTask(taskId)==null)throw new IOException("Missing task");
        String id=newId();File dst=privateFile(id),temp=new File(directory,id+".tmp");boolean success=false;
        try{
            byte[] data=bounded(text,512*1024).getBytes(java.nio.charset.StandardCharsets.UTF_8);
            try(FileOutputStream out=new FileOutputStream(temp)){out.write(data);out.getFD().sync();}
            if(!temp.renameTo(dst))throw new IOException("File commit failed");
            recordFile(taskId,id,bounded(title,512)+".txt","text/plain",dst.length(),0);success=true;return getFile(id);
        }finally{temp.delete();if(!success)dst.delete();}
    }
    private FileEntry copyIntoStore(String taskId,String name,String mime,Uri uri)throws IOException{
        String id=newId();File dst=privateFile(id);File temp=new File(directory,id+".tmp");boolean success=false;
        try{
            try(InputStream in=context.getContentResolver().openInputStream(uri);FileOutputStream out=new FileOutputStream(temp)){if(in==null)throw new IOException("File unavailable");copy(in,out,MAX_FILE_BYTES);out.getFD().sync();}
            if(!temp.renameTo(dst))throw new IOException("File commit failed");
            recordFile(taskId,id,name,mime,dst.length(),0);success=true;return getFile(id);
        }finally{temp.delete();if(!success)dst.delete();}
    }
    private void insertFile(SQLiteDatabase db,String taskId,String id,String name,String mime,long size,int version){
        ContentValues v=new ContentValues();v.put("id",id);v.put("source_task",taskId);v.put("name",name);v.put("mime",mime);v.put("size",size);v.put("version",version);v.put("created",now());db.insertOrThrow("file",null,v);associate(db,taskId,id);
        ContentValues u=new ContentValues();u.put("updated",now());db.update("task",u,"id=?",new String[]{taskId});
    }
    private void recordFile(String taskId,String id,String name,String mime,long size,int version){SQLiteDatabase db=getWritableDatabase();db.beginTransaction();try{insertFile(db,taskId,id,name,mime,size,version);db.setTransactionSuccessful();}finally{db.endTransaction();}}
    private static void associate(SQLiteDatabase db,String taskId,String id){ContentValues v=new ContentValues();v.put("task_id",taskId);v.put("file_id",id);db.insertWithOnConflict("attachment",null,v,SQLiteDatabase.CONFLICT_IGNORE);}
    synchronized void addFileToTask(String fileId,String taskId){if(getFile(fileId)==null||getTask(taskId)==null)throw new IllegalArgumentException("Unknown file or task");associate(getWritableDatabase(),taskId,fileId);}
    synchronized void favoriteFile(String id,boolean yes){ContentValues v=new ContentValues();v.put("favorite",yes?1:0);getWritableDatabase().update("file",v,"id=?",new String[]{checkId(id)});}
    Uri shareUri(String id){if(getFile(id)==null)throw new IllegalArgumentException("Unknown file");return LocalFileProvider.uriFor(context,id);}
    void exportFile(String id,Uri destination)throws IOException{
        if(getFile(id)==null||destination==null||!"content".equals(destination.getScheme()))throw new IOException("File or export destination unavailable");
        try(InputStream in=new FileInputStream(privateFile(id));OutputStream out=context.getContentResolver().openOutputStream(destination,"w")){if(out==null)throw new IOException("Cannot open destination");copy(in,out,MAX_FILE_BYTES);}
    }
    private static final Object PDF_LOCK=new Object();
    synchronized FileEntry generateExperimentPdf(String taskId)throws IOException{
        synchronized(PDF_LOCK){return generateExperimentPdfLocked(taskId);}
    }
    private FileEntry generateExperimentPdfLocked(String taskId)throws IOException{
        Task t=getTask(taskId);if(t==null)throw new IOException("Unknown task");
        int version=1;for(FileEntry f:taskFiles(taskId))if(f.sourceTaskId.equals(taskId))version=Math.max(version,f.version+1);
        String id=newId();File temp=new File(directory,id+".tmp"),dst=privateFile(id);boolean success=false;
        try{
            List<FileEntry> attachments=taskFiles(taskId);
            long imageCount=attachments.stream().filter(f->f.version==0 && f.mime.startsWith("image/")).count();
            if(imageCount>16)throw new IOException("PDF supports up to 16 photos per record");
            ExperimentPdf.write(this,t,attachments,version,temp);
            if(temp.length()>MAX_FILE_BYTES||!temp.renameTo(dst))throw new IOException("PDF commit failed");
            SQLiteDatabase db=getWritableDatabase();db.beginTransaction();
            try{
                insertFile(db,taskId,id,"实验记录-v"+version+".pdf","application/pdf",dst.length(),version);
                ContentValues u=new ContentValues();u.put("state","completed");u.put("updated",now());db.update("task",u,"id=?",new String[]{taskId});
                if("watch_experiment".equals(t.source))putSync(db,"experiment",taskId,version,false,"",new JSONArray(),0,0,null,t.pendingFields());
                db.setTransactionSuccessful();
            }finally{db.endTransaction();}
            success=true;return getFile(id);
        }finally{temp.delete();if(!success)dst.delete();}
    }
    private static int currentVersion(SQLiteDatabase db,String kind,String id){try(Cursor c=db.query("sync",new String[]{"version"},"kind=? AND id=?",new String[]{kind,id},null,null,null)){return c.moveToFirst()?c.getInt(0):0;}}
    private static void putSync(SQLiteDatabase db,String kind,String id,int version,boolean deleted,String title,JSONArray lines,int position,long expires,String source,int pending){
        ContentValues v=new ContentValues();v.put("kind",kind);v.put("id",id);v.put("version",version);v.put("acked",0);v.put("deleted",deleted?1:0);v.put("title",title);v.put("lines",lines.toString());v.put("position",position);v.put("expires",expires);v.put("source_file",source);v.put("pending_fields",pending);db.insertWithOnConflict("sync",null,v,SQLiteDatabase.CONFLICT_REPLACE);
    }
    synchronized Card saveCard(String id,String title,List<String> lines,int position,long expiresUtc,String sourceFileId){
        if(id==null)id=newId();checkId(id);title=bounded(title,64);if(title.isBlank()||lines==null||lines.size()<1||lines.size()>3||position<0||expiresUtc<0)throw new IllegalArgumentException("Invalid card");
        JSONArray a=new JSONArray();for(String line:lines){line=bounded(line,100);if(line.isBlank())throw new IllegalArgumentException("Empty card line");a.put(line);}
        if(sourceFileId!=null&&getFile(sourceFileId)==null)throw new IllegalArgumentException("Unknown source file");
        SQLiteDatabase db=getWritableDatabase();db.beginTransaction();try{putSync(db,"card",id,currentVersion(db,"card",id)+1,false,title,a,position,expiresUtc,sourceFileId,0);db.setTransactionSuccessful();}finally{db.endTransaction();}return getCard(id);
    }
    Card getCard(String id){try(Cursor c=getReadableDatabase().query("sync",null,"kind='card' AND deleted=0 AND id=?",new String[]{checkId(id)},null,null,null)){return c.moveToFirst()?new Card(c):null;}}
    List<Card> listCards(){List<Card> r=new ArrayList<>();try(Cursor c=getReadableDatabase().query("sync",null,"kind='card' AND deleted=0 AND (expires=0 OR expires>?)",new String[]{Long.toString(now()/1000)},null,null,"position,id")){while(c.moveToNext())r.add(new Card(c));}return r;}
    synchronized void deleteCard(String id){deleteSync("card",id);}
    static final class Reminder {
        public final String id,title;public final long dueUtc;public final int version;public final boolean synced,shared;
        Reminder(Cursor c){id=str(c,"id");title=str(c,"title");dueUtc=num(c,"expires");version=(int)num(c,"version");synced=version==num(c,"acked");shared=num(c,"shared")!=0;}
    }
    private static final String REMINDER_QUERY="SELECT p.id,p.title,p.due AS expires,p.version,COALESCE(s.acked,0) AS acked, CASE WHEN s.id IS NULL THEN 0 ELSE 1 END AS shared FROM phone_reminder p LEFT JOIN sync s ON s.id=p.id AND s.kind='reminder'";
    List<Reminder> listReminders(){List<Reminder> r=new ArrayList<>();try(Cursor c=getReadableDatabase().rawQuery(REMINDER_QUERY+" WHERE p.due>? ORDER BY p.due,p.id",new String[]{Long.toString(now()/1000)})){while(c.moveToNext())r.add(new Reminder(c));}return r;}
    Reminder getReminder(String id){try(Cursor c=getReadableDatabase().rawQuery(REMINDER_QUERY+" WHERE p.id=?",new String[]{checkId(id)})){return c.moveToFirst()?new Reminder(c):null;}}
    synchronized String saveReminder(String id,String title,long dueUtc){if(id==null)id=newId();checkId(id);title=bounded(title,64);if(title.isBlank()||dueUtc<=now()/1000)throw new IllegalArgumentException("Invalid reminder");SQLiteDatabase db=getWritableDatabase();db.beginTransaction();try{Reminder old=getReminder(id);int version=Math.max(old==null?0:old.version,currentVersion(db,"reminder",id))+1;
        ContentValues p=new ContentValues();p.put("id",id);p.put("title",title);p.put("due",dueUtc);p.put("version",version);db.insertWithOnConflict("phone_reminder",null,p,SQLiteDatabase.CONFLICT_REPLACE);
        putSync(db,"reminder",id,version,false,title,new JSONArray(),0,dueUtc,null,0);db.setTransactionSuccessful();}finally{db.endTransaction();}return id;}
    synchronized void deleteReminder(String id){SQLiteDatabase db=getWritableDatabase();db.beginTransaction();try{deleteSync("reminder",id);db.delete("phone_reminder","id=?",new String[]{checkId(id)});db.setTransactionSuccessful();}finally{db.endTransaction();}}
    private void deleteSync(String kind,String id){checkId(id);SQLiteDatabase db=getWritableDatabase();db.beginTransaction();try(Cursor c=db.query("sync",new String[]{"version","deleted"},"kind=? AND id=?",new String[]{kind,id},null,null,null)){if(c.moveToFirst()&&c.getInt(1)==0)putSync(db,kind,id,c.getInt(0)+1,true,"",new JSONArray(),0,0,null,0);db.setTransactionSuccessful();}finally{db.endTransaction();}}
    synchronized List<PendingItem> pendingSync(long nowUtc){
        // A watch may have received an earlier version with a later expiration.
        // Never replay the expired payload; send a newer tombstone instead.
        SQLiteDatabase db=getWritableDatabase();db.beginTransaction();
        try{
            db.execSQL("UPDATE sync SET version=version+1, deleted=1, acked=0, title='', lines='[]', expires=0 WHERE kind IN ('card','reminder') AND deleted=0 AND expires>0 AND expires<=?",new Object[]{nowUtc});
            db.setTransactionSuccessful();
        }finally{db.endTransaction();}
        List<PendingItem> result=new ArrayList<>();
        try(Cursor c=getReadableDatabase().query("sync",null,"acked < version AND (deleted=1 OR expires=0 OR expires>?)",new String[]{Long.toString(nowUtc)},null,null,"kind,id")){
            while(c.moveToNext()){String kind=str(c,"kind"),id=str(c,"id");int version=(int)num(c,"version");boolean deleted=num(c,"deleted")!=0;JSONObject d=new JSONObject();
                try{d.put("experiment".equals(kind)?"task_id":"item_id",id);d.put("version",version);String op=kind+(deleted?".delete":".upsert");
                    if("experiment".equals(kind)){op="experiment.result";d.put("pending_fields",num(c,"pending_fields"));}
                    else if(!deleted){d.put("title",str(c,"title"));if("card".equals(kind)){d.put("lines",new JSONArray(str(c,"lines")));d.put("position",num(c,"position"));d.put("expires_utc",num(c,"expires"));}else d.put("due_utc",num(c,"expires"));}
                    result.add(new PendingItem(kind,id,version,op,d));
                }catch(JSONException e){throw new IllegalStateException(e);}
            }
        }return result;
    }
    boolean experimentReceiptPending(String id){try(Cursor c=getReadableDatabase().rawQuery("SELECT 1 FROM sync WHERE kind='experiment' AND id=? AND acked<version",new String[]{checkId(id)})){return c.moveToFirst();}}
    synchronized boolean ackSync(PendingItem item){ContentValues v=new ContentValues();v.put("acked",item.version);return getWritableDatabase().update("sync",v,"kind=? AND id=? AND version=?",new String[]{item.kind,item.id,Integer.toString(item.version)})==1;}
    /** Explicitly repairing the SAME watch: requeue only current state. Do not call for a different watch. */
    synchronized void invalidateSyncReceipts(){ContentValues v=new ContentValues();v.put("acked",0);getWritableDatabase().update("sync",v,null,null);}
    /** When unbinding, remove the old device's queued shares. Source files and tasks stay local. */
    synchronized void clearWatchSync(){getWritableDatabase().delete("sync",null,null);}
}
