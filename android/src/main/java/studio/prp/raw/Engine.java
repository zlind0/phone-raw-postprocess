package studio.prp.raw;

import android.content.*;
import android.graphics.*;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.system.Os;
import androidx.exifinterface.media.ExifInterface;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;

final class Engine {
    static { System.loadLibrary("rawstudio"); }
    static native byte[] run(int op, byte[] path, float[] args);
    static native void exportFile(String path, float[] args, String output, int quality,
                                  int percent, int longest, boolean avif, Metadata metadata) throws IOException;

    static float[] defaults() {
        return new float[]{0,0,0,0,0,0,0,0,0,0, 0,0,1,1, 1,0,0,0,1,0,0,0,1,
                75,0,0,0,0, 1,1,1, 31,4,50};
    }
    static String hash(String key) {
        try {
            byte[] digest = MessageDigest.getInstance("SHA-256").digest(key.getBytes(StandardCharsets.UTF_8));
            return android.util.Base64.encodeToString(digest, 11);
        } catch (Exception e) { throw new AssertionError(e); }
    }
    static float[] values(JSONArray a) throws Exception {
        float[] v = new float[a.length()];
        for (int i=0; i<v.length; i++) v[i]=(float)a.getDouble(i);
        return v;
    }

    // A stable, source-specific path keeps the C++ frame cache valid when
    // Android reuses descriptor numbers. Only one engine job runs at a time.
    static final class Source implements AutoCloseable {
        final File file;
        ParcelFileDescriptor fd;
        Source(Context context, Uri uri, String key) throws Exception {
            ContentResolver resolver=context.getContentResolver();
            if ("media".equals(uri.getAuthority()) && context.checkSelfPermission(
                    android.Manifest.permission.ACCESS_MEDIA_LOCATION)==android.content.pm.PackageManager.PERMISSION_GRANTED)
                uri=MediaStore.setRequireOriginal(uri);
            file=new File(context.getCacheDir(),key+".raw");
            file.delete();
            try {
                fd=resolver.openFileDescriptor(uri,"r");
                if(fd==null) throw new IOException("无法读取原片");
                if(fd.getStatSize()>0) {
                    Os.symlink("/proc/self/fd/"+fd.getFd(),file.getPath());
                    if(file.canRead()) return;
                    file.delete();
                }
                try(InputStream in=new ParcelFileDescriptor.AutoCloseInputStream(fd);
                    OutputStream out=new FileOutputStream(file)) {
                    fd=null;
                    copy(in,out);
                }
            } catch(Exception e) { close(); throw e; }
        }
        byte[] call(int op,float... args) {
            return run(op,file.getPath().getBytes(StandardCharsets.UTF_8),args);
        }
        String text(int op,float... args) { return new String(call(op,args),StandardCharsets.UTF_8); }
        float[] autoAdjust(float[] args) throws Exception {
            return values(new JSONObject(text(8,args)).getJSONArray("values"));
        }
        String camera() {
            String[] meta=text(0).split("\t");
            return meta[0]+" / "+meta[1]+" / "+meta[2]+" mm";
        }
        JSONObject chart() throws Exception {
            return new JSONObject(text(5,values(new JSONArray(text(4)))));
        }
        public void close() throws IOException {
            file.delete();
            if(fd!=null) fd.close();
        }
    }
    static void copy(InputStream in,OutputStream out) throws IOException {
        byte[] block=new byte[256*1024];
        for(int n; (n=in.read(block))!=-1;) out.write(block,0,n);
    }

    // Serialize standard photographic tags once for both JPEG APP1 and AVIF Exif.
    // Offsets, sensor layout, vendor blobs and the old thumbnail belong to the RAW.
    static final class Metadata {
        private final File source;
        private final boolean dng,avif;
        Metadata(File source,boolean dng,boolean avif) { this.source=source; this.dng=dng; this.avif=avif; }
        byte[] exif(int width,int height) throws IOException {
            if(dng) {
                byte[] data=DngExif.read(source,width,height,avif);
                if(data!=null) return data;
            }
            ExifInterface input=new ExifInterface(source);
            File tmp=File.createTempFile("tags",".jpg",source.getParentFile());
            try {
                try(OutputStream out=new FileOutputStream(tmp)) {
                    Bitmap.createBitmap(1,1,Bitmap.Config.ARGB_8888).compress(Bitmap.CompressFormat.JPEG,90,out);
                }
                ExifInterface dest=new ExifInterface(tmp);
                for(java.lang.reflect.Field field:ExifInterface.class.getFields()) {
                    if(field.getType()!=String.class || !field.getName().startsWith("TAG_")) continue;
                    String tag;
                    try { tag=(String)field.get(null); } catch(IllegalAccessException ignored) { continue; }
                    if(tag.matches("Thumbnail.*|.*Offset|.*ByteCount.*|Strip.*|.*JPEGInterchange.*|DNG.*|.*CFA.*|MakerNote|Xmp|XMP|Compression|BitsPerSample|SamplesPerPixel|PhotometricInterpretation|PlanarConfiguration|RowsPerStrip|BlackLevel.*|WhiteLevel|DefaultCropSize|.*SubSampling|NewSubfileType|SubfileType|JpgFromRaw.*")) continue;
                    String value=input.getAttribute(tag);
                    if(value!=null) dest.setAttribute(tag,value);
                }
                dest.setAttribute(ExifInterface.TAG_ORIENTATION,"1");
                dest.setAttribute(ExifInterface.TAG_IMAGE_WIDTH,""+width);
                dest.setAttribute(ExifInterface.TAG_IMAGE_LENGTH,""+height);
                dest.setAttribute(ExifInterface.TAG_PIXEL_X_DIMENSION,""+width);
                dest.setAttribute(ExifInterface.TAG_PIXEL_Y_DIMENSION,""+height);
                dest.setAttribute(ExifInterface.TAG_COLOR_SPACE,"1");
                dest.saveAttributes();
                try(DataInputStream in=new DataInputStream(new FileInputStream(tmp))) {
                    if(in.readUnsignedShort()!=0xffd8) throw new IOException("EXIF 写入失败");
                    while(true) {
                        int tag=in.readUnsignedShort(), size=in.readUnsignedShort()-2;
                        if(size<0) throw new IOException("EXIF 长度无效");
                        byte[] segment=new byte[size];
                        in.readFully(segment);
                        if(tag==0xffe1 && size>=6 && segment[0]=='E' && segment[1]=='x')
                            return Arrays.copyOfRange(segment,6,size);
                    }
                }
            } finally { tmp.delete(); }
        }
    }
}
