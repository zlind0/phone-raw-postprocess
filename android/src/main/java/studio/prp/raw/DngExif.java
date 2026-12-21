package studio.prp.raw;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.*;

// DNG may put exposure tags in IFD0 (TIFF/EP) instead of the Exif sub-IFD.
// Copy raw field bytes to preserve rational precision, text encodings and GPS.
// Regenerate the offsets. RAW strips, thumbnails and sensor tags are not RGB metadata.
final class DngExif {
    private static final int EXIF=34665, GPS=34853, INTEROP=40965;
    private static final int[] UNIT={0,1,1,2,4,8,1,1,2,4,8,4,8};
    private static final Set<Integer> PRIMARY=new HashSet<>(Arrays.asList(
        269,270,271,272,282,283,285,296,305,306,315,316,33432,40091,40092,40093,40094,40095));
    private static final class Field {
        final int type,count;
        final byte[] data;
        Field(int type,int count,byte[] data) {this.type=type;this.count=count;this.data=data;}
    }
    private final RandomAccessFile file;
    private final ByteOrder order;
    private final ByteBuffer out;
    private int remaining;

    static byte[] read(File source,int width,int height,boolean avif) throws IOException {
        try(RandomAccessFile file=new RandomAccessFile(source,"r")) {
            int mark=file.readUnsignedShort();
            if(mark!=0x4949 && mark!=0x4d4d) return null;
            ByteOrder order=mark==0x4949?ByteOrder.LITTLE_ENDIAN:ByteOrder.BIG_ENDIAN;
            DngExif reader=new DngExif(file,order,avif?4*1024*1024:65527);
            ByteBuffer header=reader.readAt(2,6);
            if(header.getShort()!=42) return null;
            return reader.serialize(header.getInt(),width,height);
        }
    }
    private DngExif(RandomAccessFile file,ByteOrder order,int limit) {
        this.file=file;this.order=order;remaining=limit;
        out=ByteBuffer.allocate(limit).order(order);
    }
    private ByteBuffer readAt(long offset,int size) throws IOException {
        if(offset<0 || offset>file.length()-size) throw new IOException("DNG 元数据偏移无效");
        byte[] bytes=new byte[size];
        file.seek(offset); file.readFully(bytes);
        return ByteBuffer.wrap(bytes).order(order);
    }
    private static boolean photoTag(int tag) {
        return tag==33434 || tag==33437 || tag>=34850 && tag<=34869 ||
                tag>=36864 && tag<=36882 || tag>=37121 && tag<=37122 ||
                tag>=37377 && tag<=37396 || tag==37500 || tag==37510 ||
                tag>=37520 && tag<=37522 || tag>=37888 && tag<=37893 ||
                tag>=40960 && tag<=40965 || tag>=41483 && tag<=41495 ||
                tag>=41728 && tag<=41730 || tag>=41985 && tag<=42037 ||
                tag==42240;
    }
    private Map<Integer,Field> directory(int offset,int kind) throws IOException {
        Map<Integer,Field> fields=new TreeMap<>();
        if(offset==0) return fields;
        long start=Integer.toUnsignedLong(offset);
        int count=readAt(start,2).getShort()&65535;
        if(count>4096) throw new IOException("DNG 元数据目录过大");
        ByteBuffer entries=readAt(start+2,count*12);
        for(int i=0;i<count;i++) {
            int tag=entries.getShort()&65535,type=entries.getShort()&65535;
            int units=entries.getInt(),data=entries.getInt();
            if(kind==0 && !PRIMARY.contains(tag) && !photoTag(tag) && tag!=EXIF && tag!=GPS) continue;
            if(type<1 || type>=UNIT.length || units<1) continue;
            long bytes=(long)units*UNIT[type];
            if(bytes>remaining) throw new IOException("元数据过大，无法完整嵌入成片");
            remaining-=(int)bytes;
            byte[] value=bytes<=4?Arrays.copyOf(ByteBuffer.allocate(4).order(order).putInt(data).array(),(int)bytes)
                :readAt(Integer.toUnsignedLong(data),(int)bytes).array();
            fields.put(tag,new Field(type,units,value));
        }
        return fields;
    }
    private int pointer(Map<Integer,Field> fields,int tag) {
        Field field=fields.remove(tag);
        return field!=null && field.data.length==4?ByteBuffer.wrap(field.data).order(order).getInt():0;
    }
    private Field number(int value,boolean small) {
        ByteBuffer b=ByteBuffer.allocate(small?2:4).order(order);
        if(small) b.putShort((short)value); else b.putInt(value);
        return new Field(small?3:4,1,b.array());
    }
    private byte[] serialize(int first,int width,int height) throws IOException {
        Map<Integer,Field> root=directory(first,0);
        Map<Integer,Field> exif=directory(pointer(root,EXIF),EXIF);
        Map<Integer,Field> gps=directory(pointer(root,GPS),GPS);
        for(int tag:new ArrayList<>(root.keySet()))
            if(photoTag(tag)) exif.putIfAbsent(tag,root.remove(tag));
        Map<Integer,Field> interop=directory(pointer(exif,INTEROP),INTEROP);
        root.put(256,number(width,false)); root.put(257,number(height,false));
        root.put(274,number(1,true));
        exif.put(40961,number(1,true));
        exif.put(40962,number(width,false)); exif.put(40963,number(height,false));
        root.put(EXIF,number(0,false));
        if(!gps.isEmpty()) root.put(GPS,number(0,false));
        if(!interop.isEmpty()) exif.put(INTEROP,number(0,false));
        int exifOffset=8+size(root), gpsOffset=exifOffset+size(exif);
        int interopOffset=gpsOffset+size(gps);
        if(interopOffset+size(interop)>out.capacity()) throw new IOException("EXIF 长度超过格式限制");
        root.put(EXIF,number(exifOffset,false));
        if(!gps.isEmpty()) root.put(GPS,number(gpsOffset,false));
        if(!interop.isEmpty()) exif.put(INTEROP,number(interopOffset,false));
        out.putShort((short)(order==ByteOrder.LITTLE_ENDIAN?0x4949:0x4d4d)).putShort((short)42).putInt(8);
        write(root); write(exif); write(gps); write(interop);
        return Arrays.copyOf(out.array(),out.position());
    }
    private int size(Map<Integer,Field> fields) {
        if(fields.isEmpty()) return 0;
        int bytes=6+12*fields.size();
        for(Field f:fields.values()) if(f.data.length>4) bytes+=(f.data.length+1)&~1;
        return bytes;
    }
    private void write(Map<Integer,Field> fields) {
        if(fields.isEmpty()) return;
        int offset=out.position()+6+12*fields.size();
        out.putShort((short)fields.size());
        for(Map.Entry<Integer,Field> entry:fields.entrySet()) {
            Field f=entry.getValue();
            out.putShort(entry.getKey().shortValue()).putShort((short)f.type).putInt(f.count);
            if(f.data.length<=4) out.put(Arrays.copyOf(f.data,4));
            else {
                out.putInt(offset);
                System.arraycopy(f.data,0,out.array(),offset,f.data.length);
                offset+=(f.data.length+1)&~1;
            }
        }
        out.putInt(0); out.position(offset);
    }
}
