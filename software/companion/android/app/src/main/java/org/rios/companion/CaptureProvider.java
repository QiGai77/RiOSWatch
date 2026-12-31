package org.rios.companion;

import android.content.*;
import android.database.*;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.*;

/** Single-use private camera output; Android grants the selected camera only this URI. */
public final class CaptureProvider extends ContentProvider {
    static Uri create(Context c)throws IOException{
        File dir=new File(c.getCacheDir(),"rios-camera");if(!dir.exists()&&!dir.mkdirs())throw new IOException("Camera cache unavailable");
        String id=LocalCompanionStore.newId();File f=new File(dir,id+".jpg");if(!f.createNewFile())throw new IOException("Camera file collision");
        return new Uri.Builder().scheme("content").authority(c.getPackageName()+".capture").appendPath("photo").appendPath(id).build();
    }
    static boolean hasImage(Context c,Uri uri){try{File f=file(c,uri);if(f.length()<=0||f.length()>LocalCompanionStore.MAX_FILE_BYTES)return false;android.graphics.BitmapFactory.Options o=new android.graphics.BitmapFactory.Options();o.inJustDecodeBounds=true;android.graphics.BitmapFactory.decodeFile(f.getPath(),o);return o.outWidth>0&&o.outHeight>0;}catch(Exception e){return false;}}
    static void remove(Context c,Uri uri){try{file(c,uri).delete();}catch(Exception ignored){}}
    private static File file(Context c,Uri uri)throws FileNotFoundException{
        if(uri==null||!(c.getPackageName()+".capture").equals(uri.getAuthority())||uri.getPathSegments().size()!=2||!"photo".equals(uri.getPathSegments().get(0)))throw new FileNotFoundException("Invalid capture URI");
        String id=LocalCompanionStore.checkId(uri.getLastPathSegment());
        File f=new File(new File(c.getCacheDir(),"rios-camera"),id+".jpg");
        if(!f.isFile())throw new FileNotFoundException("Capture unavailable");return f;
    }
    @Override public boolean onCreate(){return true;}
    @Override public String getType(Uri uri){return "image/jpeg";}
    @Override public ParcelFileDescriptor openFile(Uri uri,String mode)throws FileNotFoundException{
        File f=file(getContext(),uri);
        if("r".equals(mode))return ParcelFileDescriptor.open(f,ParcelFileDescriptor.MODE_READ_ONLY);
        if("w".equals(mode)||"wt".equals(mode)||"rw".equals(mode))return ParcelFileDescriptor.open(f,ParcelFileDescriptor.MODE_READ_WRITE|ParcelFileDescriptor.MODE_TRUNCATE);
        throw new FileNotFoundException("Unsupported capture mode");
    }
    @Override public Cursor query(Uri uri,String[] projection,String selection,String[] args,String sort){
        String[] cols=projection==null?new String[]{OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE}:projection;MatrixCursor out=new MatrixCursor(cols);
        try{File f=file(getContext(),uri);Object[] row=new Object[cols.length];for(int i=0;i<cols.length;i++){if(OpenableColumns.DISPLAY_NAME.equals(cols[i]))row[i]="Experiment photo.jpg";else if(OpenableColumns.SIZE.equals(cols[i]))row[i]=f.length();}out.addRow(row);}catch(Exception ignored){}return out;
    }
    @Override public Uri insert(Uri u,ContentValues v){throw new UnsupportedOperationException();}
    @Override public int update(Uri u,ContentValues v,String s,String[] a){throw new UnsupportedOperationException();}
    @Override public int delete(Uri u,String s,String[] a){throw new UnsupportedOperationException();}
}
