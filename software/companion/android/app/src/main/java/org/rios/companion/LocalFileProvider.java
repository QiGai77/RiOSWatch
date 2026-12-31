package org.rios.companion;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;

/** Non-exported, read-only provider. A caller needs an explicit Android URI grant. */
public final class LocalFileProvider extends ContentProvider {
    static Uri uriFor(Context context,String id){return new Uri.Builder().scheme("content").authority(context.getPackageName()+".localfiles").appendPath("file").appendPath(LocalCompanionStore.checkId(id)).build();}
    @Override public boolean onCreate(){return true;}
    private String id(Uri uri){if(uri.getPathSegments().size()!=2||!"file".equals(uri.getPathSegments().get(0))||!((getContext().getPackageName()+".localfiles").equals(uri.getAuthority())))throw new IllegalArgumentException("Invalid URI");return LocalCompanionStore.checkId(uri.getLastPathSegment());}
    @Override public ParcelFileDescriptor openFile(Uri uri,String mode)throws FileNotFoundException{
        if(!"r".equals(mode))throw new FileNotFoundException("Read only");
        try(LocalCompanionStore store=new LocalCompanionStore(getContext())){
            String id=id(uri);if(store.getFile(id)==null)throw new FileNotFoundException("Unavailable file");File path=store.privateFile(id);return ParcelFileDescriptor.open(path,ParcelFileDescriptor.MODE_READ_ONLY);
        }
    }
    @Override public String getType(Uri uri){try(LocalCompanionStore store=new LocalCompanionStore(getContext())){LocalCompanionStore.FileEntry f=store.getFile(id(uri));return f==null?null:f.mime;}}
    @Override public Cursor query(Uri uri,String[] projection,String selection,String[] args,String sort){
        String[] cols=projection==null?new String[]{OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE}:projection;
        MatrixCursor c=new MatrixCursor(cols);
        try(LocalCompanionStore store=new LocalCompanionStore(getContext())){LocalCompanionStore.FileEntry f=store.getFile(id(uri));if(f!=null){Object[] row=new Object[cols.length];for(int i=0;i<cols.length;i++){if(OpenableColumns.DISPLAY_NAME.equals(cols[i]))row[i]=f.name;else if(OpenableColumns.SIZE.equals(cols[i]))row[i]=f.size;}c.addRow(row);}}
        return c;
    }
    @Override public Uri insert(Uri uri,ContentValues values){throw new UnsupportedOperationException("Read only");}
    @Override public int update(Uri uri,ContentValues values,String selection,String[] args){throw new UnsupportedOperationException("Read only");}
    @Override public int delete(Uri uri,String selection,String[] args){throw new UnsupportedOperationException("Read only");}
}
