package studio.prp.raw;

import android.app.*;
import android.content.*;
import android.database.ContentObserver;
import android.graphics.*;
import android.graphics.drawable.*;
import android.net.Uri;
import android.os.*;
import android.provider.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.lang.ref.WeakReference;
import java.util.*;
import java.util.concurrent.*;
import static android.content.pm.PackageManager.PERMISSION_GRANTED;
import studio.prp.raw.Library.Photo;
import static android.view.ViewGroup.LayoutParams.*;

public class MainActivity extends Activity {
    static final int BG=0xff101114, PANEL=0xff1d2025, WHITE=0xfff5f5f5, MUTED=0xffa2a8b1, GOLD=0xffffc66c;
    static final int TREE=10, CHART=11, DELETE=12, WRITE=13;
    static final ExecutorService worker=Executors.newSingleThreadExecutor();
    private static final ExecutorService cacheReads=Executors.newSingleThreadExecutor();
    private static final ExecutorService previews=Executors.newFixedThreadPool(2);
    Library lib;
    SharedPreferences prefs;
    LinearLayout page,bar;
    GridView grid;
    TextView empty;
    Develop editor;
    List<Photo> photos=new ArrayList<>();
    final Set<Photo> selected=new LinkedHashSet<>();
    String folder="";
    int filter;
    private Parcelable gridState;
    private int firstVisible,lastVisible,photoIndex=-1;
    private CancellationSignal placeholderRequest;
    long from=0,until=Long.MAX_VALUE;
    volatile int generation;
    boolean settings,busy;
    Runnable afterWrite;
    final Handler handler=new Handler(Looper.getMainLooper());
    private final Runnable refreshMedia=()->{
        if(grid!=null && !busy) scanGallery();
    };
    private final ContentObserver mediaChanges=new ContentObserver(handler) {
        @Override public void onChange(boolean selfChange) {
            if(grid==null || busy) return;
            handler.removeCallbacks(refreshMedia);
            handler.postDelayed(refreshMedia,350);
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        lib=new Library(this);
        prefs=lib.prefs;
        if(state!=null) {
            gridState=state.getParcelable("grid");
            firstVisible=state.getInt("first");
            lastVisible=state.getInt("last");
            photoIndex=state.getInt("photoIndex",-1);
            folder=state.getString("folder","");
            filter=state.getInt("filter");
            from=state.getLong("from");
            until=state.getLong("until",Long.MAX_VALUE);
        }
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(BG);
        page=column();
        page.setBackgroundColor(BG);
        page.setOnApplyWindowInsetsListener((v,i)->{
            Insets pad=i.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            v.setPadding(pad.left,pad.top,pad.right,pad.bottom);
            return i;
        });
        setContentView(page);
        String permission=Build.VERSION.SDK_INT>=33?"android.permission.READ_MEDIA_IMAGES":"android.permission.READ_EXTERNAL_STORAGE";
        if(checkSelfPermission(permission)!=PERMISSION_GRANTED && state==null) requestLibraryAccess(permission);
    }
    void requestLibraryAccess(String permission) {
        String gps=android.Manifest.permission.ACCESS_MEDIA_LOCATION;
        requestPermissions(Build.VERSION.SDK_INT>=34 ?
            new String[]{permission,gps,android.Manifest.permission.READ_MEDIA_VISUAL_USER_SELECTED}:
            new String[]{permission,gps},1);
    }
    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        rememberGrid();
        state.putParcelable("grid",gridState);
        state.putInt("first",firstVisible);
        state.putInt("last",lastVisible);
        state.putInt("photoIndex",photoIndex);
        state.putString("folder",folder);
        state.putInt("filter",filter);
        state.putLong("from",from);
        state.putLong("until",until);
    }
    @Override protected void onResume() {
        super.onResume();
        lib.resolver.registerContentObserver(MediaStore.Images.Media.EXTERNAL_CONTENT_URI,true,mediaChanges);
        lib.resolver.registerContentObserver(Library.IMAGES,true,mediaChanges);
        if(!busy && !settings && editor==null) gallery();
    }
    @Override protected void onPause() {
        lib.resolver.unregisterContentObserver(mediaChanges);
        handler.removeCallbacks(refreshMedia);
        super.onPause();
    }
    @Override protected void onDestroy() { generation++; handler.removeCallbacksAndMessages(null); super.onDestroy(); }
    @Override public void onBackPressed() {
        if(busy) { toast("正在处理，请稍候"); return; }
        if(editor!=null || settings) gallery();
        else if(!selected.isEmpty()) { selected.clear(); refreshSelection(); }
        else super.onBackPressed();
    }
    int dp(int v) { return Math.round(v*getResources().getDisplayMetrics().density); }
    LinearLayout column() { LinearLayout l=new LinearLayout(this); l.setOrientation(LinearLayout.VERTICAL); return l; }
    LinearLayout row() { LinearLayout l=new LinearLayout(this); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    LinearLayout.LayoutParams fill() { return new LinearLayout.LayoutParams(MATCH_PARENT,0,1); }
    LinearLayout.LayoutParams stretch() { return new LinearLayout.LayoutParams(0,WRAP_CONTENT,1); }
    TextView label(String s,int size,int color) {
        TextView t=new TextView(this);
        t.setText(s); t.setTextSize(size); t.setTextColor(color); t.setGravity(Gravity.CENTER_VERTICAL);
        t.setPadding(dp(12),dp(8),dp(12),dp(8));
        return t;
    }
    GradientDrawable shape(int color,int radius) {
        GradientDrawable d=new GradientDrawable(); d.setColor(color); d.setCornerRadius(dp(radius)); return d;
    }
    TextView button(String s,Runnable action) {
        TextView b=label(s,15,WHITE); b.setGravity(Gravity.CENTER); b.setMinHeight(dp(46));
        b.setBackground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x44ffffff),null,shape(WHITE,12)));
        b.setOnClickListener(v->action.run()); return b;
    }
    void icon(LinearLayout l,int res,String title,Runnable click) {
        ImageButton b=new ImageButton(this); b.setImageResource(res); b.setContentDescription(title);
        b.setBackgroundResource(android.R.drawable.list_selector_background);
        b.setOnClickListener(v->click.run()); l.addView(b,dp(48),dp(48));
    }
    void title(LinearLayout l,String s) {
        TextView t=label(s,17,WHITE); t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setSingleLine(); t.setEllipsize(android.text.TextUtils.TruncateAt.END); l.addView(t,stretch());
    }
    void toast(String text) { runOnUiThread(()->Toast.makeText(this,text,Toast.LENGTH_LONG).show()); }
    void fail(Exception e) {
        android.util.Log.e("RawStudio","操作失败",e);
        toast(e.getMessage()==null?"操作失败":e.getMessage());
    }
    private void rememberGrid() {
        if(grid==null || grid.getChildCount()==0) return;
        gridState=grid.onSaveInstanceState();
        firstVisible=grid.getFirstVisiblePosition();
        lastVisible=grid.getLastVisiblePosition();
    }
    void begin(boolean edit) {
        rememberGrid();
        grid=null;
        if(placeholderRequest!=null) { placeholderRequest.cancel(); placeholderRequest=null; }
        generation++;
        page.removeAllViews(); bar=row(); page.addView(bar,MATCH_PARENT,dp(56));
        WindowInsetsController c=getWindow().getInsetsController();
        if(edit) c.hide(WindowInsets.Type.statusBars()); else c.show(WindowInsets.Type.statusBars());
    }
    String folderName() {
        if(folder.isEmpty()) return "全部 RAW";
        String id=DocumentsContract.getTreeDocumentId(Uri.parse(folder));
        return id.substring(Math.max(id.lastIndexOf('/'),id.lastIndexOf(':'))+1);
    }
    void switchPhoto(Develop source,int step) {
        int next=photoIndex+step;
        if(editor!=source || busy || next<0 || next>=photos.size()) return;
        openPhoto(next,null);
    }
    private void openPhoto(int index,Drawable placeholder) {
        begin(true);
        photoIndex=index;
        Photo photo=photos.get(index);
        Develop current=editor=new Develop(this,photo);
        current.show(placeholder);
        if(placeholder!=null) return;
        CancellationSignal signal=placeholderRequest=new CancellationSignal();
        previews.execute(()->{
            if(signal.isCanceled()) return;
            Bitmap cached=lib.cachedThumbnail(photo);
            Bitmap bitmap=cached!=null?cached:lib.systemThumbnail(photo,signal);
            if(bitmap!=null) runOnUiThread(()->{
                if(editor==current && !signal.isCanceled()) current.showPlaceholder(bitmap);
            });
        });
    }
    void gallery() {
        editor=null; settings=false; selected.clear(); begin(false);
        header();
        empty=label("正在读取图库…",15,MUTED); empty.setGravity(Gravity.CENTER);
        empty.setOnClickListener(v->folders());
        page.addView(empty,fill());
        grid=new GridView(this);
        grid.setNumColumns(prefs.getInt("cols",3)); grid.setHorizontalSpacing(dp(2)); grid.setVerticalSpacing(dp(2));
        grid.setStretchMode(GridView.STRETCH_COLUMN_WIDTH); grid.setClipToPadding(false);
        grid.setOnItemLongClickListener((a,v,i,id)->{ toggle(photos.get(i)); return true; });
        grid.setOnItemClickListener((a,v,i,id)->{
            Photo p=photos.get(i);
            if(!selected.isEmpty()) toggle(p);
            else openPhoto(i,((Tile)v).image.getDrawable());
        });
        page.addView(grid,fill());
        grid.setVisibility(View.GONE);
        scanGallery();
    }
    private void scanGallery() {
        int token=generation;
        String root=folder;
        int mode=filter;
        long start=from,end=until;
        worker.execute(()->{
            if(token!=generation) return;
            try {
                List<Photo> scanned=lib.scan(root,mode,start,end);
                runOnUiThread(()->{
                    if(token!=generation) return;
                    empty.setText("这里没有符合条件的 RAW\n\n点此添加文件夹");
                    empty.setVisibility(scanned.isEmpty()?View.VISIBLE:View.GONE);
                    grid.setVisibility(scanned.isEmpty()?View.GONE:View.VISIBLE);
                    if(grid.getAdapter()==null) {
                        photos=scanned;
                        grid.setAdapter(new Tiles());
                        // Restore the exact row offset unless swiping left the old viewport.
                        // A deleted item yields its slot to the next photo, or the last one.
                        if(!photos.isEmpty()) {
                            int target=Math.min(photoIndex,photos.size()-1);
                            if(target>=0 && (target<firstVisible || target>lastVisible))
                                grid.setSelection(target);
                            else if(gridState!=null) grid.onRestoreInstanceState(gridState);
                        }
                        photoIndex=-1;
                    } else {
                        // Keep scroll position, loaded thumbnails and selection on external changes.
                        Map<String,Photo> previous=new HashMap<>();
                        for(Photo p:photos) previous.put(p.key,p);
                        photos=scanned;
                        for(int i=0;i<photos.size();i++) {
                            Photo current=photos.get(i), old=previous.get(current.key);
                            if(old!=null && old.name.equals(current.name) && old.date==current.date) {
                                old.exported=current.exported;
                                photos.set(i,old);
                            }
                        }
                        selected.retainAll(new HashSet<>(photos));
                        refreshSelection();
                    }
                });
            } catch(Exception e) {
                runOnUiThread(()->{ if(token==generation) { empty.setText("无法读取，点此重新选择文件夹"); fail(e); } });
            }
        });
    }
    void toggle(Photo p) { if(!selected.remove(p)) selected.add(p); refreshSelection(); }
    void refreshSelection() { header(); ((Tiles)grid.getAdapter()).notifyDataSetChanged(); }
    void header() {
        bar.removeAllViews();
        if(selected.isEmpty()) {
            icon(bar,R.drawable.folder,"文件夹",this::folders);
            title(bar,folderName()+(filter==1?" · 已导出":filter==2?" · 未导出":"")+(from>0?" · 日期":""));
            icon(bar,R.drawable.filter,"筛选",this::filters);
            icon(bar,R.drawable.settings,"设置",this::settings);
        } else {
            icon(bar,R.drawable.close,"取消选择",()->{ selected.clear(); refreshSelection(); });
            title(bar,"已选 "+selected.size());
            bar.addView(button("全选",()->{selected.addAll(photos); refreshSelection();}));
            icon(bar,R.drawable.download,"批量导出",()->export(new ArrayList<>(selected)));
            icon(bar,R.drawable.delete,"批量删除",()->delete(new ArrayList<>(selected)));
        }
    }
    class Tile extends FrameLayout {
        final ImageView image=new ImageView(MainActivity.this);
        final TextView badge=label("",11,WHITE);
        Photo bound;
        volatile CancellationSignal request;
        void bind(Photo p) {
            if(request!=null) request.cancel();
            bound=p;
            image.setImageDrawable(null);
            setContentDescription(p.name);
            int token=generation;
            CancellationSignal signal=new CancellationSignal();
            request=signal;
            cacheReads.execute(()->{
                if(token!=generation || request!=signal) return;
                Bitmap cached=lib.cachedThumbnail(p);
                if(cached!=null) {
                    display(cached,token,signal);
                    worker.execute(()->lib.touch(p));
                    return;
                }
                previews.execute(()->loadPreview(p,token,signal));
            });
        }
        void loadPreview(Photo p,int token,CancellationSignal signal) {
            if(token!=generation || request!=signal) return;
            Bitmap preview=lib.systemThumbnail(p,signal);
            if(token!=generation || request!=signal) return;
            if(preview!=null) display(preview,token,signal);
            // Once a tile is recycled, queued renders must not pin its bitmap.
            WeakReference<Bitmap> shown=new WeakReference<>(preview);
            worker.execute(()->{
                if(token!=generation || request!=signal) return;
                Bitmap current=shown.get();
                try {
                    Bitmap result=lib.thumbnail(p,current);
                    if(result!=current) display(result,token,signal);
                } catch(Exception e) {
                    android.util.Log.w("RawStudio",p.name,e);
                    if(current==null) display(null,token,signal);
                }
            });
        }
        void display(Bitmap bitmap,int token,CancellationSignal signal) {
            runOnUiThread(()->{
                if(token!=generation || request!=signal) return;
                if(bitmap!=null) image.setImageBitmap(bitmap);
                else image.setImageResource(android.R.drawable.ic_menu_report_image);
            });
        }
        Tile() {
            super(MainActivity.this); setBackgroundColor(PANEL);
            image.setScaleType(ImageView.ScaleType.CENTER_CROP); addView(image,MATCH_PARENT,MATCH_PARENT);
            badge.setPadding(dp(6),dp(3),dp(6),dp(3));
            FrameLayout.LayoutParams params=new FrameLayout.LayoutParams(WRAP_CONTENT,WRAP_CONTENT,Gravity.END|Gravity.TOP);
            params.setMargins(0,dp(5),dp(5),0); addView(badge,params);
        }
        @Override protected void onMeasure(int w,int h) { super.onMeasure(w,w); }
    }
    class Tiles extends BaseAdapter {
        public int getCount(){return photos.size();}
        public Object getItem(int i){return photos.get(i);}
        public long getItemId(int i){return i;}
        public View getView(int i,View reuse,ViewGroup parent) {
            Tile tile=reuse==null?new Tile():(Tile)reuse;
            Photo p=photos.get(i); boolean chosen=selected.contains(p);
            tile.badge.setText(chosen?"✓":p.exported?"已导出":prefs.contains("edit"+p.key)?"已调整":"");
            tile.badge.setVisibility(tile.badge.length()>0?View.VISIBLE:View.GONE);
            tile.badge.setTextColor(chosen?BG:WHITE); tile.badge.setBackground(shape(chosen?GOLD:0x99000000,8));
            int pad=chosen?dp(4):0; tile.setPadding(pad,pad,pad,pad);
            tile.setBackgroundColor(chosen?GOLD:PANEL);
            if(tile.bound!=p) tile.bind(p);
            return tile;
        }
    }
    private void resetGridPosition() {
        gridState=null;
        photoIndex=-1;
        grid=null;
    }
    void folders() {
        List<String> roots=new ArrayList<>(prefs.getStringSet("trees",Collections.emptySet()));
        List<String> names=new ArrayList<>(); names.add("系统图库 · 全部 RAW");
        for(String r:roots) names.add(DocumentsContract.getTreeDocumentId(Uri.parse(r)));
        names.add("＋  添加文件夹");
        new AlertDialog.Builder(this).setTitle("文件夹").setItems(names.toArray(new String[0]),(d,i)->{
            if(i==names.size()-1) startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),TREE);
            else { folder=i==0?"":roots.get(i-1); resetGridPosition(); gallery(); }
        }).show();
    }
    void filters() {
        String date=from==0?"按日期筛选":android.text.format.DateFormat.format("yyyy-MM-dd",from).toString();
        new AlertDialog.Builder(this).setTitle("筛选").setItems(new String[]{"全部状态","已导出","未导出",date,"清除全部筛选"},(d,i)->{
            if(i==3) {
                Calendar c=Calendar.getInstance(); if(from>0) c.setTimeInMillis(from);
                new DatePickerDialog(this,(v,y,m,day)->{
                    c.clear(); c.set(y,m,day); from=c.getTimeInMillis(); c.add(Calendar.DATE,1); until=c.getTimeInMillis(); resetGridPosition(); gallery();
                },c.get(Calendar.YEAR),c.get(Calendar.MONTH),c.get(Calendar.DAY_OF_MONTH)).show();
                return;
            }
            if(i==4) { from=0; until=Long.MAX_VALUE; filter=0; } else filter=i;
            resetGridPosition(); gallery();
        }).show();
    }
    void setting(LinearLayout list,String name,String value,Runnable action) {
        LinearLayout line=row(); line.setBackground(shape(PANEL,12));
        line.addView(label(name,15,WHITE),stretch()); line.addView(label(value+"  ›",14,GOLD));
        line.setOnClickListener(v->action.run());
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(MATCH_PARENT,dp(54)); lp.bottomMargin=dp(4);
        list.addView(line,lp);
    }
    void number(LinearLayout list,String title,String key,int def,int min,int max,String unit) {
        int value=prefs.getInt(key,def);
        setting(list,title,value==0?"不限":value+unit,()->{
            EditText box=new EditText(this); box.setInputType(android.text.InputType.TYPE_CLASS_NUMBER);
            box.setText(""+value); box.selectAll();
            AlertDialog dialog=new AlertDialog.Builder(this).setTitle(title).setMessage(min+" – "+max+unit+(min==0?"，0 表示不限":""))
                    .setView(box).setNegativeButton("取消",null).setPositiveButton("保存",null).show();
            dialog.getButton(-1).setOnClickListener(v->{
                try {
                    int n=Integer.parseInt(box.getText().toString());
                    if(n>=min && n<=max) {
                        prefs.edit().putInt(key,n).apply();
                        if(key.equals("cache")) worker.execute(lib::trim);
                        dialog.dismiss(); settings(); return;
                    }
                } catch(NumberFormatException ignored) {}
                box.setError("请输入范围内的整数");
            });
        });
    }
    void settings() {
        settings=true; begin(false);
        icon(bar,R.drawable.back,"返回",this::gallery); title(bar,"设置");
        ScrollView scroll=new ScrollView(this); page.addView(scroll,fill());
        LinearLayout list=column(); list.setPadding(dp(14),dp(12),dp(14),dp(24)); scroll.addView(list);
        list.addView(label("导出   /   "+Library.DEST,13,MUTED));
        setting(list,"格式",prefs.getBoolean("avif",false)?"AVIF":"JPG",()->new AlertDialog.Builder(this)
                .setItems(new String[]{"JPG","AVIF"},(d,i)->{prefs.edit().putBoolean("avif",i==1).apply(); settings();}).show());
        number(list,"质量","quality",95,1,100,"%");
        number(list,"分辨率","percent",100,1,100,"%");
        number(list,"最长边像素","max",0,0,65535," px");
        list.addView(label("默认调整",13,MUTED));
        Switch auto=new Switch(this);
        auto.setText("自动曝光与白平衡");
        auto.setTextSize(15);
        auto.setTextColor(WHITE);
        auto.setBackground(shape(PANEL,12));
        auto.setPadding(dp(12),0,dp(12),0);
        auto.setChecked(prefs.getBoolean(Library.AUTO_ADJUST,true));
        auto.setOnCheckedChangeListener((button,on)->prefs.edit().putBoolean(Library.AUTO_ADJUST,on).apply());
        list.addView(auto,MATCH_PARENT,dp(54));
        list.addView(label("用于未编辑照片的预览和导出，不覆盖已有调整。",13,MUTED));
        list.addView(label("相册",13,MUTED));
        String images=Build.VERSION.SDK_INT>=33?android.Manifest.permission.READ_MEDIA_IMAGES:android.Manifest.permission.READ_EXTERNAL_STORAGE;
        if(checkSelfPermission(images)!=PERMISSION_GRANTED)
            setting(list,"图库访问权限","重新选择",()->requestLibraryAccess(images));
        number(list,"缩略图大小","cols",3,2,7," 列");
        number(list,"缓存上限","cache",512,1,32768," MB");

        list.addView(label("色彩校准",13,MUTED));
        setting(list,"校准管理",Calibration.cameras(prefs).size()+" 个镜头",this::manage);
    }
    CalibrationManager manager;
    void manage() {
        manager=new CalibrationManager(this);
        manager.show();
    }

    ProgressDialog progress(String text) {
        busy=true; getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        return ProgressDialog.show(this,"RAW Studio",text,true,false);
    }
    void finishProgress(ProgressDialog d) {
        busy=false; getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); d.dismiss();
    }
    void export(List<Photo> batch) {
        boolean avif=prefs.getBoolean("avif",false);
        ProgressDialog dialog=progress("正在检查目标文件…");
        worker.execute(()->{
            Map<Photo,Uri> targets=new LinkedHashMap<>();
            Set<String> names=new HashSet<>();
            try {
                for(Photo p:batch) {
                    String name=p.output(avif);
                    if(!names.add(name.toLowerCase(Locale.ROOT))) throw new IOException("选中了多个同名文件，请分别导出 "+name);
                    targets.put(p,lib.conflict(name));
                }
                runOnUiThread(()->{
                    finishProgress(dialog);
                    List<Uri> conflicts=new ArrayList<>();
                    for(Uri u:targets.values()) if(u!=null) conflicts.add(u);
                    if(conflicts.isEmpty()) writeBatch(targets,avif);
                    else new AlertDialog.Builder(this).setTitle("覆盖已有文件？")
                        .setMessage(Library.DEST+" 中有 "+conflicts.size()+" 个同名文件。")
                        .setNegativeButton("取消",null).setPositiveButton("覆盖",(d,i)->{
                            List<Uri> request=new ArrayList<>();
                            for(Uri u:conflicts) if(!lib.owned(u) && checkUriPermission(u,android.os.Process.myPid(),android.os.Process.myUid(),
                                    Intent.FLAG_GRANT_WRITE_URI_PERMISSION)!=PERMISSION_GRANTED) request.add(u);
                            if(request.isEmpty()) writeBatch(targets,avif);
                            else {
                                afterWrite=()->writeBatch(targets,avif);
                                launch(MediaStore.createWriteRequest(lib.resolver,request),WRITE);
                            }
                        }).show();
                });
            } catch(Exception e) { runOnUiThread(()->{finishProgress(dialog); fail(e);}); }
        });
    }
    void writeBatch(Map<Photo,Uri> targets,boolean avif) {
        ProgressDialog dialog=progress("正在导出…");
        worker.execute(()->{
            List<Photo> done=new ArrayList<>();
            List<String> errors=new ArrayList<>();
            for(Photo p:targets.keySet()) {
                String status=(done.size()+errors.size()+1)+" / "+targets.size()+"   "+p.name;
                runOnUiThread(()->dialog.setMessage(status));
                try { lib.export(p,avif,targets.get(p)); done.add(p); }
                catch(Exception e) { android.util.Log.e("RawStudio",p.name,e); errors.add(p.name+" · "+e.getMessage()); }
            }
            runOnUiThread(()->{
                finishProgress(dialog);
                if(editor!=null) {
                    if(errors.isEmpty()) toast("已保存至 "+Library.DEST);
                    else new AlertDialog.Builder(this).setTitle("导出失败")
                            .setMessage(String.join("\n",errors)).setPositiveButton("确定",null).show();
                    return;
                }
                AlertDialog.Builder result=new AlertDialog.Builder(this).setTitle("已导出 "+done.size()+" / "+targets.size())
                    .setMessage(errors.isEmpty()?Library.DEST:String.join("\n",errors))
                    .setCancelable(false).setPositiveButton("完成",(d,i)->gallery());
                if(!done.isEmpty()) result.setNegativeButton("删除成功项的 RAW",(d,i)->{
                    ProgressDialog check=progress("正在核对成片…");
                    worker.execute(()->{
                        done.removeIf(p->!lib.exists(p,avif));
                        runOnUiThread(()->{
                            finishProgress(check);
                            if(done.isEmpty()) {toast("成片已不可用，原片已保留"); gallery();}
                            else delete(done);
                        });
                    });
                });
                result.show();
            });
        });
    }
    void launch(PendingIntent action,int code) {
        try { startIntentSenderForResult(action.getIntentSender(),code,null,0,0,0); }
        catch(Exception e) { fail(e); }
    }
    void delete(List<Photo> items) {
        new AlertDialog.Builder(this).setTitle("删除 "+items.size()+" 张 RAW 原片？")
            .setMessage("删除后无法在应用内恢复。已导出的成片会保留。")
            .setNegativeButton("取消",null).setPositiveButton("删除原片",(d,i)->{
                List<Uri> media=new ArrayList<>(),docs=new ArrayList<>();
                for(Photo p:items) (p.media()?media:docs).add(p.uri);
                if(!media.isEmpty()) {
                    try { launch(MediaStore.createDeleteRequest(lib.resolver,media),DELETE); }
                    catch(Exception e) { fail(e); }
                }
                if(!docs.isEmpty()) worker.execute(()->{
                    for(Uri u:docs) try {
                        if(!DocumentsContract.deleteDocument(lib.resolver,u)) throw new IOException("无法删除 "+u);
                    } catch(Exception e) { fail(e); }
                    runOnUiThread(this::gallery);
                });
            }).show();
    }
    @Override protected void onActivityResult(int code,int result,Intent data) {
        super.onActivityResult(code,result,data);
        if(result!=RESULT_OK) return;
        try {
            // onResume rebuilds the grid once the system delete dialog closes.
            if(code==DELETE) editor=null;
            if(code==WRITE && afterWrite!=null) { afterWrite.run(); afterWrite=null; }
            if(code==CHART) {
                if(manager==null) manage();
                manager.importChart(data.getData());
            }
            if(code==TREE) {
                Uri uri=data.getData();
                int flags=Intent.FLAG_GRANT_READ_URI_PERMISSION;
                if((data.getFlags() & Intent.FLAG_GRANT_WRITE_URI_PERMISSION)!=0)
                    flags |= Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
                lib.resolver.takePersistableUriPermission(uri,flags);
                Set<String> roots=new LinkedHashSet<>(prefs.getStringSet("trees",Collections.emptySet()));
                roots.add(uri.toString()); folder=uri.toString(); resetGridPosition();
                prefs.edit().putStringSet("trees",roots).apply();
            }
        } catch(Exception e) { fail(e); }
    }
}
