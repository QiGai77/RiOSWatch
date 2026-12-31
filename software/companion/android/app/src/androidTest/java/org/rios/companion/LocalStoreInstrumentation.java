package org.rios.companion;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.pdf.PdfRenderer;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import java.io.File;
import java.util.List;

/** Install only as a debug test runner. Each run uses a unique private DB/directory. */
public final class LocalStoreInstrumentation extends Instrumentation {
    @Override public void onCreate(Bundle args){super.onCreate(args);start();}
    @Override public void onStart(){
        String suffix=LocalCompanionStore.newId(),db="test-local-"+suffix+".db",dir="test-local-"+suffix;
        Context c=getTargetContext();Bundle result=new Bundle();
        try{
            runTests(c,db,dir);
            result.putString("stream","\nPASS LocalStoreInstrumentation: duplicate task identity, versioned PDF, stale ACK, latest outbox, expiry, reopen, file association, reminder tombstone\n");
            finish(Activity.RESULT_OK,result);
        }catch(Throwable failure){result.putString("stream","\nFAIL "+android.util.Log.getStackTraceString(failure));finish(Activity.RESULT_CANCELED,result);}
        finally{
            c.deleteDatabase(db);
            File d=new File(c.getFilesDir(),dir);File[] files=d.listFiles();if(files!=null)for(File f:files)f.delete();d.delete();
        }
    }
    private static void check(boolean yes,String message){if(!yes)throw new AssertionError(message);}
    private static void runTests(Context c,String db,String dir)throws Exception{
        String id=LocalCompanionStore.newId(),cardId,reminderId,v1Id,v2Id;long now=System.currentTimeMillis()/1000;
        try(LocalCompanionStore s=new LocalCompanionStore(c,db,dir)){
            check(s.acceptExperiment(id,"实验记录").id.equals(id),"watch id preserved");
            s.updateExperiment(id,"示波器试验","0–10 V","2.54","V","\n多页备注："+ "中文字符".repeat(950));
            check(s.acceptExperiment(id,"实验记录").reading.equals("2.54"),"duplicate task preserves edits");
            LocalCompanionStore.FileEntry text=s.importText(id,"原始记录","真实录入文本\n2.54 V");
            Bitmap testPhoto=Bitmap.createBitmap(200,100,Bitmap.Config.ARGB_8888);
            try{testPhoto.eraseColor(0xff1144aa);LocalCompanionStore.FileEntry photo=s.importBitmap(id,testPhoto);check(photo.mime.equals("image/png")&&photo.size>0,"captured image storage");}finally{testPhoto.recycle();}
            LocalCompanionStore.Task another=s.createTask("另一任务","补充记录","phone");
            s.addFileToTask(text.id,another.id);s.favoriteFile(text.id,true);
            check(s.taskFiles(another.id).get(0).sourceTaskId.equals(id),"source original preserved");
            check(s.getFile(text.id).favorite,"favorite persisted");
            LocalCompanionStore.FileEntry first=s.generateExperimentPdf(id);v1Id=first.id;
            check(first.version==1,"first version");check(s.experimentReceiptPending(id),"watch result remains unconfirmed");check(s.privateFile(first.id).isFile(),"PDF stored");
            try(ParcelFileDescriptor fd=ParcelFileDescriptor.open(s.privateFile(first.id),ParcelFileDescriptor.MODE_READ_ONLY);PdfRenderer pdf=new PdfRenderer(fd)){
                check(pdf.getPageCount()>1,"PDF paginates long CJK notes");
                try(PdfRenderer.Page page=pdf.openPage(0)){Bitmap b=Bitmap.createBitmap(page.getWidth(),page.getHeight(),Bitmap.Config.ARGB_8888);page.render(b,null,null,PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);boolean visible=false;for(int y=40;y<500&&!visible;y++)for(int x=40;x<500;x++){int pixel=b.getPixel(x,y);if((pixel&0x00ffffff)<0x00cccccc){visible=true;break;}}b.recycle();check(visible,"native PDF render has visible content");}
            }
            LocalCompanionStore.PendingItem old=s.pendingSync(now).stream().filter(p->p.op.equals("experiment.result")).findFirst().orElseThrow();
            s.updateExperiment(id,"示波器试验","0–10 V","2540","mV","");
            LocalCompanionStore.FileEntry second=s.generateExperimentPdf(id);v2Id=second.id;
            check(second.version==2&&!v1Id.equals(v2Id)&&s.privateFile(v1Id).isFile(),"immutable second PDF version");
            check(!s.ackSync(old),"stale experiment ACK cannot acknowledge v2");
            LocalCompanionStore.PendingItem latest=s.pendingSync(now).stream().filter(p->p.op.equals("experiment.result")).findFirst().orElseThrow();
            check(latest.version==2&&latest.data.getInt("pending_fields")==1,"actual missing count");
            check(s.ackSync(latest),"exact experiment ACK");check(!s.experimentReceiptPending(id),"watch result receipt confirmed");
            LocalCompanionStore.Card card=s.saveCard(null,"数据",List.of("2540 mV"),0,now+120,second.id);cardId=card.id;
            LocalCompanionStore.PendingItem cardOld=s.pendingSync(now).stream().filter(p->p.id.equals(cardId)).findFirst().orElseThrow();
            s.saveCard(cardId,"更正",List.of("2.54 V"),1,now+120,second.id);
            check(!s.ackSync(cardOld),"stale card ACK rejected");
            check(s.pendingSync(now).stream().filter(p->p.id.equals(cardId)).count()==1,"only latest pending version");
            check(s.pendingSync(now+200).stream().noneMatch(p->p.id.equals(cardId)&&p.op.equals("card.upsert")),"expired card payload suppressed");
            s.deleteCard(cardId);check(s.listCards().isEmpty(),"delete hidden");
            check(s.pendingSync(now).stream().anyMatch(p->p.id.equals(cardId)&&p.op.equals("card.delete")&&p.version==3),"tombstone");
            reminderId=s.saveReminder(null,"复核量程",now+180);check(s.listReminders().size()==1,"reminder added");
            s.deleteReminder(reminderId);
            String persisted=s.saveReminder(null,"手机独立提醒",now+300);check(s.getReminder(persisted)!=null,"alarm callback can read reminder");
        }
        try(LocalCompanionStore s=new LocalCompanionStore(c,db,dir)){
            check(s.getTask(id).unit.equals("mV")&&s.getTask(id).state.equals("completed"),"task after reopen");
            check(s.getFile(v1Id).version==1&&s.getFile(v2Id).version==2,"both versions after reopen");
            check(s.pendingSync(now).stream().anyMatch(p->p.id.equals(cardId)&&p.op.equals("card.delete")),"card tombstone after reopen");
            check(s.pendingSync(now).stream().anyMatch(p->p.id.equals(reminderId)&&p.op.equals("reminder.delete")),"reminder tombstone after reopen");
            s.clearWatchSync();check(s.listReminders().stream().anyMatch(r->r.title.equals("手机独立提醒")&&!r.shared),"unpair preserves phone reminder");
        }
    }
}
