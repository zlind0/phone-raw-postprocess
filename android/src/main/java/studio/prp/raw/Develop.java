package studio.prp.raw;

import android.content.res.ColorStateList;
import android.graphics.*;
import android.view.*;
import android.widget.*;
import java.util.*;
import studio.prp.raw.Library.Photo;
import static android.view.ViewGroup.LayoutParams.*;
import static studio.prp.raw.MainActivity.*;

final class Develop {
    private final MainActivity a;
    private final Photo photo;
    private final ZoomImage image;
    private int shownRevision=-1, detailRevision=-1;
    private volatile boolean enlarged;
    private final TextView status;
    private final LinearLayout tabs,tools;
    private final ScrollView panel;
    private final SeekBar[] sliders=new SeekBar[34];
    private final TextView[] numbers=new TextView[34];
    private Calibration.Edit edit;
    private float[] v,displayed;
    private volatile int revision;
    private static final String PANEL_OPEN="editorPanelOpen";
    private int group;
    private static final String[] groups={"光线","色彩","HDR","细节","构图","RAW","校准"};
    private static final int[] icons={R.drawable.light,R.drawable.colour,R.drawable.hdr,R.drawable.detail,
        R.drawable.crop,R.drawable.sensor,R.drawable.calibrate};
    private static final String[] names={"曝光","色温","色调","高光","阴影","白点","黑点","降噪","旋转","微调",
        "左边","上边","右边","下边","","","","","","","","","","HDR 强度","清晰度","去朦胧","饱和度","自然饱和度",
        "","","","","动态压缩","局部对比"};
    private static final int[][] controls={{0,3,4,5,6},{1,2,26,27},{23,32,33},{24,25,7},{9,10,11,12,13},{},{}};
    private static final String[] raw={"基准曝光","相机曲线","白平衡归一化","AHD 去马赛克","镜头光学校正"};

    Develop(MainActivity a,Photo p) {
        this.a=a; photo=p;
        if(a.editor!=null) group=a.editor.group;
        image=new ZoomImage(a,this::zoomChanged,step->a.switchPhoto(this,step));
        status=a.label("",12,MUTED);
        status.setGravity(Gravity.CENTER);
        tabs=a.row(); tools=a.column();
        panel=new ScrollView(a) {
            @Override protected void onMeasure(int w,int h) {
                int limit=(int)(a.page.getHeight()*.48f);
                if(limit>0) h=MeasureSpec.makeMeasureSpec(Math.min(limit,MeasureSpec.getSize(h)),MeasureSpec.AT_MOST);
                super.onMeasure(w,h);
            }
        };
    }

    void show(android.graphics.drawable.Drawable placeholder) {
        a.icon(a.bar,R.drawable.back,"保存并返回",a::gallery);
        a.title(a.bar,photo.name);
        a.icon(a.bar,R.drawable.download,"导出",()->a.export(Collections.singletonList(photo)));
        a.icon(a.bar,R.drawable.delete,"删除",()->a.delete(Collections.singletonList(photo)));
        FrameLayout preview=new FrameLayout(a);
        preview.addView(image,MATCH_PARENT,MATCH_PARENT);
        preview.addView(status,new FrameLayout.LayoutParams(WRAP_CONTENT,WRAP_CONTENT,Gravity.END|Gravity.TOP));
        status.setShadowLayer(4,0,1,Color.BLACK);
        a.page.addView(preview,a.fill());
        image.setImageDrawable(placeholder);
        panel.addView(tools);
        tools.setPadding(a.dp(4),0,a.dp(4),a.dp(6));
        panel.setVisibility(a.prefs.getBoolean(PANEL_OPEN,true)?View.VISIBLE:View.GONE);
        a.page.addView(panel,MATCH_PARENT,WRAP_CONTENT);
        tabs.setBackgroundColor(PANEL);
        a.page.addView(tabs,MATCH_PARENT,a.dp(54));
        for(int i=0;i<groups.length;i++) {
            int index=i;
            ImageButton b=new ImageButton(a);
            b.setContentDescription(groups[i]); b.setTooltipText(groups[i]);
            b.setImageResource(icons[i]);
            b.setOnClickListener(view->selectTab(index));
            tabs.addView(b,new LinearLayout.LayoutParams(0,MATCH_PARENT,1));
        }
        updateTabs();
        load();
    }
    void load() {
        int request=++revision, token=a.generation;
        a.handler.removeCallbacks(pending);
        status.setText(a.lib.autoEnabled(photo)?"正在自动调整…":"读取校准…");
        tools.removeAllViews(); edit=null;
        worker.execute(()->{
            if(token!=a.generation || request!=revision) return;
            try(Engine.Source source=a.lib.open(photo)) {
                Calibration.Edit recipe=a.lib.recipe(photo,source);
                a.runOnUiThread(()->{
                    if(a.editor!=this || request!=revision) return;
                    edit=recipe; v=edit.values;
                    choose(group);
                    schedule(0);
                });
            } catch(Exception e) {
                a.runOnUiThread(()->{if(a.editor==this) {status.setText("读取失败");a.fail(e);}});
            }
        });
    }

    private TextView compact(String text,int size,int color) {
        TextView t=a.label(text,size,color);
        t.setPadding(a.dp(9),0,a.dp(5),0);
        return t;
    }
    private void action(LinearLayout row,String title,Runnable click) {
        TextView t=a.button(title,click);
        t.setTextSize(13); t.setTextColor(GOLD);
        t.setPadding(a.dp(10),0,a.dp(10),0);
        row.addView(t,WRAP_CONTENT,a.dp(40));
    }
    void showPlaceholder(Bitmap bitmap) {
        if(displayed==null) image.setImageBitmap(bitmap);
    }
    private void selectTab(int index) {
        if(index!=group) {
            panel.setVisibility(View.VISIBLE);
            choose(index);
        } else {
            panel.setVisibility(panel.getVisibility()==View.VISIBLE?View.GONE:View.VISIBLE);
            updateTabs();
        }
        a.prefs.edit().putBoolean(PANEL_OPEN,panel.getVisibility()==View.VISIBLE).apply();
    }
    private void updateTabs() {
        int active=panel.getVisibility()==View.VISIBLE?group:-1;
        for(int i=0;i<groups.length;i++) {
            ImageButton b=(ImageButton)tabs.getChildAt(i);
            b.setSelected(i==active); b.setColorFilter(i==active?GOLD:MUTED);
            b.setBackgroundColor(i==active?0xff393127:Color.TRANSPARENT);
        }
    }
    void choose(int g) {
        group=g;
        updateTabs();
        if(edit==null) return;
        tools.removeAllViews(); panel.scrollTo(0,0);
        LinearLayout head=a.row();
        TextView title=compact(groups[g],15,WHITE);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        head.addView(title,a.stretch());
        tools.addView(head,MATCH_PARENT,a.dp(40));
        if(g==0) action(head,"自动曝光与白平衡",()->analyze(8));
        if(g==4) {
            action(head,"右转 90°",()->{v[8]=(v[8]+1)%4; resetCrop();});
            action(head,"校平",()->analyze(6));
            action(head,"取消裁剪",this::resetCrop);
        }
        if(g==5) {
            action(head,"全部重置",()->{
                System.arraycopy(Engine.defaults(),0,v,0,v.length);
                edit.enabled=null; edit.useNeutral=false;
                changed(); choose(group);
            });
            boolean chartExposure=edit.profile!=null && edit.useNeutral;
            if(chartExposure) tools.addView(a.label("使用色卡曝光时，基准曝光和白平衡归一化暂停生效",13,MUTED));
            for(int i=0;i<raw.length;i++) {
                int bit=1<<i;
                toggle(raw[i],((int)v[31]&bit)!=0,!(chartExposure && (i==0 || i==2)),on->{
                    int mask=(int)v[31];
                    v[31]=on?mask|bit:mask&~bit;
                    changed();
                });
            }
        }
        if(g==6) calibration(head);
        for(int i:controls[g]) addSlider(i);
    }
    private void toggle(String label,boolean checked,boolean enabled,java.util.function.Consumer<Boolean> change) {
        Switch s=new Switch(a);
        s.setText(label); s.setTextSize(14); s.setChecked(checked);
        s.setEnabled(enabled); s.setAlpha(enabled?1:.45f);
        s.setPadding(a.dp(10),0,a.dp(12),0);
        s.setThumbTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked},{}},new int[]{GOLD,MUTED}));
        s.setOnCheckedChangeListener((b,on)->change.accept(on));
        tools.addView(s,MATCH_PARENT,a.dp(40));
    }
    private void calibration(LinearLayout head) {
        Calibration profile=edit.profile;
        action(head,"校准管理",a::manage);
        tools.addView(a.label(edit.camera,13,MUTED));
        if(profile==null) {
            tools.addView(a.label("未匹配到该镜头的校准，请导入同镜头拍摄的色卡。",14,GOLD));
            return;
        }
        tools.addView(a.label(profile.name+"   ·   "+profile.score(),13,GOLD));
        toggle("应用色彩校准",edit.active(),true,on->{
            edit.enabled=on;
            changed(); choose(group);
        });
        toggle("使用色卡白平衡与曝光",edit.useNeutral,true,on->{
            edit.useNeutral=on; changed();
        });
        LinearLayout line=a.row();
        line.addView(compact(edit.enabled==null?"跟随镜头设置":"此照片已单独设置",13,MUTED),a.stretch());
        if(edit.enabled!=null) action(line,"恢复跟随",()->{edit.enabled=null; changed(); choose(group);});
        tools.addView(line,MATCH_PARENT,a.dp(36));
    }
    private void addSlider(int i) {
        LinearLayout line=a.row();
        line.addView(compact(names[i],13,WHITE),a.dp(88),MATCH_PARENT);
        SeekBar slider=sliders[i]=new SeekBar(a);
        slider.setContentDescription(names[i]);
        slider.setProgressTintList(ColorStateList.valueOf(GOLD));
        slider.setThumbTintList(ColorStateList.valueOf(GOLD));
        line.addView(slider,new LinearLayout.LayoutParams(0,MATCH_PARENT,1));
        TextView number=numbers[i]=compact("",13,GOLD);
        number.setGravity(Gravity.CENTER);
        number.setPadding(0,0,0,0);
        number.setContentDescription("重置"+names[i]);
        number.setOnClickListener(view->{set(i,i==12 || i==13?0:Engine.defaults()[i]); sync(i); changed();});
        line.addView(number,a.dp(60),MATCH_PARENT);
        tools.addView(line,MATCH_PARENT,a.dp(38));
        sync(i);
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener(){
            public void onStartTrackingTouch(SeekBar s) {}
            public void onProgressChanged(SeekBar s,int progress,boolean user) {
                if(!user) return;
                set(i,(progress+min(i))/(float)factor(i));
                number.setText(format(i));
                immediate();
                schedule(155);
            }
            public void onStopTrackingTouch(SeekBar s) { changed(); }
        });
    }
    private void set(int i,float next) {
        if(i>=10 && i<=13) {
            int start=10+i%2;
            if(i<12) {
                v[start+2]+=v[start]-next;
                v[start]=next;
            } else v[start+2]=1-v[start]-next;
            int opposite=i<12?i+2:i-2;
            if(sliders[opposite]!=null) sync(opposite);
        } else v[i]=next;
    }
    private void sync(int i) {
        sliders[i].setMax(max(i)-min(i));
        sliders[i].setProgress(Math.round(current(i)*factor(i))-min(i));
        numbers[i].setText(format(i));
    }
    private int factor(int i) { return i==0?20:i==9?10:i>=10 && i<=13?100:1; }
    private int max(int i) {
        if(i>=10 && i<=13) return Math.max(0,95-Math.round(current(i<12?i+2:i-2)*100));
        return i==0?80:i==9?150:i==32?16:100;
    }
    private int min(int i) {
        if(i==32) return 1;
        return i==7 || i==23 || i==33 || i>=10 && i<=13?0:-max(i);
    }
    private float current(int i) { return i==12 || i==13?1-v[i]-v[i-2]:v[i]; }
    private String format(int i) {
        if(i==0) return String.format(Locale.ROOT,"%.2f",v[0]);
        if(i==9) return String.format(Locale.ROOT,"%.1f°",v[9]);
        if(i>=10 && i<=13) return Math.round(current(i)*100)+"%";
        return Math.round(v[i])+(i==32?"×":"");
    }
    private void resetCrop() { v[10]=v[11]=0; v[12]=v[13]=1; choose(group); changed(); }
    private void changed() {
        try { edit.save(a.prefs,photo.key); } catch(Exception e) { a.fail(e); }
        schedule(0);
    }

    // Hardware-accelerated display approximation. The shared renderer replaces
    // it after a pause and is the only source for previews on disk and exports.
    void immediate() {
        if(displayed==null) return;
        float ev=(v[0]-displayed[0])*.45f, warm=(v[1]-displayed[1])*.004f;
        float tint=(v[2]-displayed[2])*.003f;
        ColorMatrix m=new ColorMatrix();
        m.setScale((float)Math.pow(2,ev+warm),(float)Math.pow(2,ev+tint),(float)Math.pow(2,ev-warm),1);
        ColorMatrix saturation=new ColorMatrix();
        saturation.setSaturation(Math.max(0,1+(v[26]-displayed[26]+.5f*(v[27]-displayed[27]))*.01f));
        m.postConcat(saturation);
        image.setColorFilter(new ColorMatrixColorFilter(m));
    }
    private final Runnable pending=this::render;
    void schedule(int delay) {
        revision++;
        a.handler.removeCallbacks(pending);
        a.handler.postDelayed(pending,delay);
    }
    void render() {
        if(a.editor!=this || a.isDestroyed()) return;
        int request=revision, token=a.generation;
        float[] args=v.clone();
        status.setText("正在渲染…");
        worker.execute(()->{
            if(token!=a.generation || request!=revision) return;
            try(Engine.Source source=a.lib.open(photo)) {
                byte[] data=source.call(2,args);
                if(token!=a.generation || request!=revision) return;
                Bitmap b=BitmapFactory.decodeByteArray(data,0,data.length);
                if(b==null) throw new java.io.IOException("预览失败");
                a.runOnUiThread(()->{
                    if(a.editor!=this || revision!=request) return;
                    image.clearColorFilter(); image.setImageBitmap(b); displayed=args;
                    status.setText("");
                    shownRevision=request;
                    zoomChanged();
                });
                java.io.File target=a.lib.thumb(photo);
                if(request==revision && Arrays.equals(args,a.lib.recipe(photo,source).values)) a.lib.store(photo,b,target);
            } catch(Exception e) {
                a.runOnUiThread(()->{if(a.editor==this && revision==request) {status.setText("渲染失败"); a.fail(e);}});
            }
        });
    }

    private final Runnable detail=this::renderDetail;
    private void zoomChanged() {
        enlarged=image.enlarged();
        a.handler.removeCallbacks(detail);
        if(enlarged && shownRevision==revision && detailRevision!=revision)
            a.handler.postDelayed(detail,220);
    }
    private void renderDetail() {
        if(a.editor!=this || !enlarged || shownRevision!=revision || detailRevision==revision) return;
        int request=revision, token=a.generation;
        detailRevision=request;
        float[] args=displayed;
        worker.execute(()->{
            Bitmap result=null;
            try {
                if(enlarged && request==revision && token==a.generation) {
                    try(Engine.Source source=a.lib.open(photo)) {
                        byte[] data=source.call(11,args);
                        if(enlarged && request==revision && token==a.generation)
                            result=BitmapFactory.decodeByteArray(data,0,data.length);
                    }
                }
            } catch(Exception e) {
                android.util.Log.w("RawStudio","无法加载高清预览",e);
            }
            Bitmap bitmap=result;
            a.runOnUiThread(()->{
                if(a.editor!=this || request!=revision || token!=a.generation) return;
                if(bitmap!=null) image.setImageBitmap(bitmap);
                else detailRevision=-1;
            });
        });
    }

    private void analyze(int op) {
        int request=++revision;
        a.handler.removeCallbacks(pending);
        float[] args=v.clone();
        status.setText("正在分析…");
        worker.execute(()->{
            try(Engine.Source source=a.lib.open(photo)) {
                if(op==8) {
                    System.arraycopy(source.autoAdjust(args),0,args,0,3);
                } else args[9]=Float.parseFloat(source.text(6,args));
                a.runOnUiThread(()->{
                    if(a.editor==this && request==revision) {
                        System.arraycopy(args,0,v,0,v.length);
                        choose(group); changed();
                    }
                });
            } catch(Exception e) {
                a.runOnUiThread(()->{
                    if(a.editor==this && request==revision) {schedule(0); a.fail(e);}
                });
            }
        });
    }
}
