package studio.prp.raw;

import android.content.*;
import android.database.Cursor;
import android.graphics.*;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.*;
import android.provider.DocumentsContract.Document;
import org.json.JSONArray;
import java.io.*;
import java.util.*;
import java.util.regex.Pattern;
import static android.provider.MediaStore.MediaColumns.*;

final class Library {
    static final String AUTO_ADJUST="autoExposureWhiteBalance";
    static final String DEST="Pictures/RAW Studio/";
    static final Uri IMAGES=MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
    static final Pattern RAW=Pattern.compile("(?i).+\\.(dng|nef|nrw|cr2|cr3|crw|arw|srf|sr2|raf|rw2|rwl|orf|pef|srw|3fr|iiq|erf|mos|mef|mrw|kdc|dcr|raw|x3f)");
    final Context context;
    final ContentResolver resolver;
    final SharedPreferences prefs;
    final File thumbs;
    volatile boolean hasProfiles;
    // Accessed only on the serial worker. Index once, then evict in access order.
    private final LinkedHashMap<String,File> recent=new LinkedHashMap<>(64,.75f,true);
    private long cacheBytes=-1;

    Library(Context c) {
        context=c.getApplicationContext();
        resolver=context.getContentResolver();
        prefs=context.getSharedPreferences("studio",0);
        Calibration.migrate(prefs);
        hasProfiles=!Calibration.cameras(prefs).isEmpty();
        thumbs=new File(context.getCacheDir(),"thumbs");
        thumbs.mkdirs();
    }

    static final class Photo {
        final Uri uri;
        final String name,key;
        final long date;
        boolean exported;
        Photo(Uri uri,String name,long date,long modified,long size) {
            this.uri=uri; this.name=name; this.date=date;
            key=Engine.hash(uri+"|"+modified+"|"+size);
        }
        String output(boolean avif) { return name.substring(0,name.lastIndexOf('.'))+(avif?".avif":".jpg"); }
        boolean media() { return "media".equals(uri.getAuthority()); }
    }

    List<Photo> scan(String folder,int filter,long from,long until) throws Exception {
        List<Photo> photos=new ArrayList<>();
        if(folder.isEmpty()) {
            Uri all=MediaStore.Images.Media.EXTERNAL_CONTENT_URI;
            try(Cursor c=resolver.query(all,new String[]{_ID,DISPLAY_NAME,DATE_TAKEN,DATE_MODIFIED,SIZE},
                    null,null,DATE_MODIFIED+" DESC")) {
                while(c!=null && c.moveToNext()) {
                    String name=c.getString(1);
                    if(name==null || !RAW.matcher(name).matches()) continue;
                    long date=c.getLong(2)>0?c.getLong(2):c.getLong(3)*1000;
                    photos.add(new Photo(ContentUris.withAppendedId(all,c.getLong(0)),name,date,c.getLong(3),c.getLong(4)));
                }
            }
        } else {
            Uri root=Uri.parse(folder);
            ArrayDeque<String> dirs=new ArrayDeque<>();
            Set<String> seen=new HashSet<>();
            dirs.add(DocumentsContract.getTreeDocumentId(root));
            while(!dirs.isEmpty()) {
                String dir=dirs.remove();
                if(!seen.add(dir)) continue;
                Uri children=DocumentsContract.buildChildDocumentsUriUsingTree(root,dir);
                try(Cursor c=resolver.query(children,new String[]{Document.COLUMN_DOCUMENT_ID,
                        Document.COLUMN_DISPLAY_NAME,Document.COLUMN_MIME_TYPE,Document.COLUMN_LAST_MODIFIED,
                        Document.COLUMN_SIZE},null,null,null)) {
                    while(c!=null && c.moveToNext()) {
                        String id=c.getString(0),name=c.getString(1);
                        if(Document.MIME_TYPE_DIR.equals(c.getString(2))) dirs.add(id);
                        else if(name!=null && RAW.matcher(name).matches()) {
                            Uri doc=DocumentsContract.buildDocumentUriUsingTree(root,id);
                            Uri media=null;
                            try { media=MediaStore.getMediaUri(context,doc); } catch(RuntimeException ignored) {}
                            if(media!=null && media.getPath().contains("/images/"))
                                doc=ContentUris.withAppendedId(MediaStore.Images.Media.EXTERNAL_CONTENT_URI,ContentUris.parseId(media));
                            photos.add(new Photo(doc,name,c.getLong(3),c.getLong(3),c.getLong(4)));
                        }
                    }
                }
            }
        }
        photos.removeIf(p->p.date<from || p.date>=until);
        List<Uri> outputs=new ArrayList<>();
        for(Photo p:photos) {
            Uri jpg=outputUri(p,false), avif=outputUri(p,true);
            if(jpg!=null) outputs.add(jpg);
            if(avif!=null) outputs.add(avif);
        }
        Set<Uri> published=publishedOutputs(outputs);
        for(Iterator<Photo> it=photos.iterator();it.hasNext();) {
            Photo p=it.next();
            p.exported=readable(outputUri(p,false),published)||readable(outputUri(p,true),published);
            if((filter==1 && !p.exported)||(filter==2 && p.exported)) it.remove();
        }
        photos.sort((a,b)->Long.compare(b.date,a.date));
        return photos;
    }

    private Uri outputUri(Photo p,boolean avif) {
        String saved=prefs.getString("out"+p.key+avif,null);
        return saved==null?null:Uri.parse(saved);
    }

    // Owners can still open trashed items by ID. Check collection membership
    // first, keeping the link so restoring an item can restore its badge.
    private Set<Uri> publishedOutputs(List<Uri> outputs) {
        Set<Uri> result=new HashSet<>();
        for(int start=0;start<outputs.size();start+=400) {
            int count=Math.min(400,outputs.size()-start);
            String[] ids=new String[count];
            for(int i=0;i<count;i++) ids[i]=outputs.get(start+i).getLastPathSegment();
            String where=IS_TRASHED+"=0 AND "+IS_PENDING+"=0 AND "+_ID+" IN ("+
                    String.join(",",Collections.nCopies(count,"?"))+")";
            try(Cursor c=resolver.query(IMAGES,new String[]{_ID,DISPLAY_NAME,RELATIVE_PATH},where,ids,null)) {
                while(c!=null && c.moveToNext()) {
                    String name=c.getString(1), path=c.getString(2);
                    if(name==null || name.startsWith(".") || (path!=null && ("/"+path).contains("/."))) continue;
                    result.add(ContentUris.withAppendedId(IMAGES,c.getLong(0)));
                }
            } catch(RuntimeException e) {
                android.util.Log.w("RawStudio","无法核对成片",e);
            }
        }
        return result;
    }

    private boolean readable(Uri uri,Set<Uri> published) {
        if(uri==null || !published.contains(uri)) return false;
        try(ParcelFileDescriptor fd=resolver.openFileDescriptor(uri,"r")) {
            return fd!=null && fd.getStatSize()>0;
        } catch(Exception e) { return false; }
    }

    boolean exists(Photo p,boolean avif) {
        Uri uri=outputUri(p,avif);
        return uri!=null && readable(uri,publishedOutputs(Collections.singletonList(uri)));
    }

    boolean owned(Uri uri) {
        try(Cursor c=resolver.query(uri,new String[]{OWNER_PACKAGE_NAME},null,null,null)) {
            return c!=null && c.moveToFirst() && context.getPackageName().equals(c.getString(0));
        }
    }
    Uri conflict(String name) {
        try(Cursor c=resolver.query(IMAGES,new String[]{_ID},RELATIVE_PATH+"=? AND "+DISPLAY_NAME+"=? COLLATE NOCASE",
                new String[]{DEST,name},null)) {
            return c!=null && c.moveToFirst()?ContentUris.withAppendedId(IMAGES,c.getLong(0)):null;
        }
    }

    void export(Photo p,boolean avif,Uri existing) throws Exception {
        File temp=File.createTempFile("export",".part",context.getCacheDir());
        Uri output=existing;
        try {
            try(Engine.Source raw=open(p)) {
                Engine.exportFile(raw.file.getPath(),recipe(p,raw).values,temp.getPath(),prefs.getInt("quality",95),
                        prefs.getInt("percent",100),prefs.getInt("max",0),avif,new Engine.Metadata(raw.file,p.name.toLowerCase(Locale.ROOT).endsWith(".dng"),avif));
            }
            if(temp.length()==0) throw new IOException("编码失败");
            String name=p.output(avif);
            if(!Objects.equals(existing,conflict(name))) throw new IOException("目标文件已变化，请重试");
            if(output==null) {
                ContentValues data=new ContentValues();
                data.put(DISPLAY_NAME,name);
                data.put(RELATIVE_PATH,DEST);
                data.put(MIME_TYPE,avif?"image/avif":"image/jpeg");
                data.put(IS_PENDING,1);
                data.put(DATE_TAKEN,p.date);
                output=resolver.insert(IMAGES,data);
                if(output==null) throw new IOException("无法创建成片");
            }
            try(InputStream in=new FileInputStream(temp); OutputStream out=resolver.openOutputStream(output,"wt")) {
                if(out==null) throw new IOException("无法写入成片");
                Engine.copy(in,out);
            }
            try(ParcelFileDescriptor fd=resolver.openFileDescriptor(output,"r")) {
                if(fd==null || fd.getStatSize()!=temp.length()) throw new IOException("成片写入不完整");
            }
            if(existing==null) {
                ContentValues values=new ContentValues();
                values.put(IS_PENDING,0);
                if(resolver.update(output,values,null,null)!=1) throw new IOException("无法发布成片");
            }
            SharedPreferences.Editor e=prefs.edit();
            String target=output.toString();
            if(existing!=null) for(Map.Entry<String,?> row:prefs.getAll().entrySet())
                if(row.getKey().startsWith("out") && target.equals(row.getValue())) e.remove(row.getKey());
            e.putString("out"+p.key+avif,target).apply();
        } catch(Exception e) {
            if(existing==null && output!=null) resolver.delete(output,null,null);
            throw e;
        } finally { temp.delete(); }
    }

    Engine.Source open(Photo p) throws Exception { return new Engine.Source(context,p.uri,p.key); }
    boolean autoEnabled(Photo p) {
        return prefs.getBoolean(AUTO_ADJUST,true) && !prefs.contains("edit"+p.key);
    }

    // Keep computed defaults separate from explicit edits. Metering depends on
    // lens calibration, so a replaced profile must invalidate the previous result.
    private void applyAuto(Photo p,Engine.Source source,float[] values) throws Exception {
        String key="meter:"+p.key;
        String fingerprint=Engine.hash(Arrays.toString(values))+"|";
        String cached=prefs.getString(key,"");
        float[] result;
        if(cached.startsWith(fingerprint)) {
            result=Engine.values(new JSONArray(cached.substring(fingerprint.length())));
        } else {
            result=source.autoAdjust(values);
            prefs.edit().putString(key,fingerprint+new JSONArray(result)).apply();
        }
        System.arraycopy(result,0,values,0,3);
    }

    Calibration.Edit recipe(Photo p,Engine.Source source) throws Exception {
        String camera=prefs.getString("camera:"+p.key,null);
        if(camera==null && (source!=null || hasProfiles)) {
            if(source!=null) camera=source.camera();
            else try(Engine.Source raw=open(p)) { camera=raw.camera(); }
            prefs.edit().putString("camera:"+p.key,camera).apply();
        }
        String saved=prefs.getString("edit"+p.key,null);
        float[] values=saved==null?Engine.defaults():Engine.values(new JSONArray(saved));
        Calibration.Edit edit=new Calibration.Edit(prefs,p.key,Calibration.identity(camera),values);
        if(source!=null && autoEnabled(p)) applyAuto(p,source,values);
        return edit;
    }
    File thumb(Photo p) {
        String camera=prefs.getString("camera:"+p.key,"");
        String version=prefs.getString("edit"+p.key,"")+"|"+prefs.getString(Calibration.PREFIX+Calibration.identity(camera),"")
                +"|"+(prefs.contains("matrix:"+p.key)?prefs.getBoolean("matrix:"+p.key,false):"auto")
                +"|"+prefs.getBoolean("neutral:"+p.key,false);
        if(autoEnabled(p)) version+=prefs.getString("meter:"+p.key,"");
        return new File(thumbs,p.key+"-"+Engine.hash(version)+".jpg");
    }
    // Readers only see complete files (published by rename). Keep LRU updates
    // and all Engine.Source work on the serial worker.
    Bitmap cachedThumbnail(Photo p) {
        if(hasProfiles && !prefs.contains("camera:"+p.key)) return null;
        File f=thumb(p);
        return f.exists()?BitmapFactory.decodeFile(f.getPath()):null;
    }
    void touch(Photo p) {
        File f=recent.get(p.key);
        if(f==null) f=thumb(p);
        f.setLastModified(System.currentTimeMillis());
    }
    Bitmap systemThumbnail(Photo p,android.os.CancellationSignal signal) {
        try {
            Bitmap b=resolver.loadThumbnail(p.uri,new android.util.Size(512,512),signal);
            // Some DNGs have only a 1x1 placeholder in their first directory.
            if(b!=null && Math.max(b.getWidth(),b.getHeight())>=128) return b;
        } catch(IOException | RuntimeException ignored) {
            // Providers need not support RAW thumbnails.
        }
        return null;
    }
    Bitmap thumbnail(Photo p,Bitmap preview) throws Exception {
        Calibration.Edit edit=recipe(p,null);
        File f=thumb(p);
        // A system preview is final only when no development settings apply.
        boolean metered=autoEnabled(p) && (edit.active() || prefs.contains("meter:"+p.key));
        boolean edited=prefs.contains("edit"+p.key) || edit.active() || metered;
        if(!edited && preview!=null) return store(p,preview,f);
        byte[] bytes;
        try(Engine.Source raw=open(p)) {
            if(metered) {
                applyAuto(p,raw,edit.values);
                f=thumb(p);
            }
            bytes=edited?raw.call(10,edit.values):raw.call(10);
        }
        Bitmap b=BitmapFactory.decodeByteArray(bytes,0,bytes.length);
        if(b==null) throw new IOException("缩略图解码失败");
        if(f.equals(thumb(p))) writeThumbnail(p,f,bytes,null);
        return b;
    }
    Bitmap store(Photo p,Bitmap b,File f) throws IOException {
        float scale=Math.min(1f,512f/Math.max(b.getWidth(),b.getHeight()));
        Bitmap small=Bitmap.createScaledBitmap(b,Math.max(1,Math.round(b.getWidth()*scale)),
                Math.max(1,Math.round(b.getHeight()*scale)),true);
        writeThumbnail(p,f,null,small);
        return small;
    }
    private void writeThumbnail(Photo p,File f,byte[] jpeg,Bitmap small) throws IOException {
        if(cacheBytes<0) trim();
        File tmp=File.createTempFile("thumb",".part",thumbs);
        try {
            try(OutputStream out=new FileOutputStream(tmp)) {
                if(jpeg!=null) out.write(jpeg);
                else if(!small.compress(Bitmap.CompressFormat.JPEG,88,out)) throw new IOException("缓存编码失败");
            }
            if(!f.equals(thumb(p))) return;
            File old=recent.get(p.key);
            long previous=old==null?0:old.length();
            if(!tmp.renameTo(f)) throw new IOException("缓存写入失败");
            if(old!=null && !old.equals(f)) old.delete();
            cacheBytes+=f.length()-previous;
            recent.put(p.key,f);
            trim();
        } finally {
            tmp.delete();
        }
    }
    void trim() {
        if(cacheBytes<0) {
            cacheBytes=0;
            File[] files=thumbs.listFiles();
            if(files==null) return;
            // Avoid a filesystem stat on both operands of every comparison.
            Map<File,Long> modified=new HashMap<>();
            for(File f:files) modified.put(f,f.lastModified());
            Arrays.sort(files,Comparator.comparingLong(modified::get));
            for(File f:files) {
                if(!f.getName().endsWith(".jpg") || f.getName().length()<43) { f.delete(); continue; }
                File old=recent.put(f.getName().substring(0,43),f);
                if(old!=null) { cacheBytes-=old.length(); old.delete(); }
                cacheBytes+=f.length();
            }
        }
        long limit=prefs.getInt("cache",512)*1024L*1024;
        Iterator<File> it=recent.values().iterator();
        while(cacheBytes>limit && it.hasNext()) {
            File f=it.next();
            long size=f.length();
            if(f.delete() || !f.exists()) { cacheBytes-=size; it.remove(); }
        }
    }
}
