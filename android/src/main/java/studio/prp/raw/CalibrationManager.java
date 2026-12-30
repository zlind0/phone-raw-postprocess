package studio.prp.raw;

import android.app.*;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.view.*;
import android.widget.*;
import org.json.JSONObject;
import java.util.*;
import static android.view.ViewGroup.LayoutParams.*;
import static studio.prp.raw.MainActivity.*;

final class CalibrationManager {
    private final MainActivity a;
    private final Dialog dialog;
    private final LinearLayout list;
    private boolean modified;

    CalibrationManager(MainActivity a) {
        this.a=a;
        dialog=new Dialog(a,android.R.style.Theme_Material_NoActionBar);
        LinearLayout page=a.column(),header=a.row();
        page.setBackgroundColor(BG);
        page.setOnApplyWindowInsetsListener((v,i)->{
            android.graphics.Insets pad=i.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            v.setPadding(pad.left,pad.top,pad.right,pad.bottom);
            return i;
        });
        dialog.setContentView(page);
        dialog.getWindow().setDecorFitsSystemWindows(false);
        a.icon(header,R.drawable.back,"返回",dialog::dismiss);
        a.title(header,"校准管理");
        TextView add=a.button("＋ 导入色卡",this::pick);
        add.setTextColor(GOLD);
        header.addView(add);
        page.addView(header,MATCH_PARENT,a.dp(56));
        ScrollView scroll=new ScrollView(a);
        list=a.column();
        list.setPadding(a.dp(14),0,a.dp(14),a.dp(20));
        scroll.addView(list);
        page.addView(scroll,a.fill());
        dialog.setOnDismissListener(d->{
            a.manager=null;
            if(modified && !a.isDestroyed()) {
                if(a.editor!=null) a.editor.load();
                else if(a.settings) a.settings();
            }
        });
    }
    void show() { refresh(); dialog.show(); }
    private void pick() {
        a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"),CHART);
    }
    private void update(String key,String json) {
        if(json==null) a.prefs.edit().remove(key).apply();
        else a.prefs.edit().putString(key,json).apply();
        a.lib.hasProfiles=!Calibration.cameras(a.prefs).isEmpty();
        modified=true;
        refresh();
    }
    private void refresh() {
        list.removeAllViews();
        list.addView(a.label("导入 24 色 RAW 色卡后，同一机型和镜头共用一份校准。校准后色差降低时默认自动应用。",14,MUTED));
        List<String> cameras=Calibration.cameras(a.prefs);
        if(cameras.isEmpty()) list.addView(a.label("尚未导入校准文件",16,WHITE));
        for(String camera:cameras) {
            String key=Calibration.PREFIX+camera;
            LinearLayout card=a.column();
            card.setPadding(a.dp(4),a.dp(6),a.dp(4),a.dp(4));
            card.setBackground(a.shape(PANEL,16));
            LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(MATCH_PARENT,WRAP_CONTENT);
            lp.topMargin=a.dp(12); list.addView(card,lp);
            card.addView(a.label(camera,16,WHITE));
            try {
                Calibration profile=Calibration.find(a.prefs,camera);
                card.addView(a.label(profile.name,13,MUTED));
                card.addView(a.label(profile.score()+(profile.after>=profile.before?"   色差未降低":""),14,GOLD));
                Switch automatic=new Switch(a);
                automatic.setText("同镜头自动应用");
                automatic.setChecked(profile.automatic);
                automatic.setPadding(a.dp(12),0,a.dp(12),0);
                automatic.setOnCheckedChangeListener((b,on)->{
                    try {
                        JSONObject json=new JSONObject(a.prefs.getString(key,""));
                        update(key,json.put("automatic",on).toString());
                    } catch(Exception e) { a.fail(e); }
                });
                card.addView(automatic,MATCH_PARENT,a.dp(46));
            } catch(Exception e) { card.addView(a.label("文件无效，请重新导入",14,GOLD)); }
            LinearLayout buttons=a.row();
            buttons.addView(a.button("重新导入",this::pick),a.stretch());
            buttons.addView(a.button("移除校准",()->new AlertDialog.Builder(a)
                    .setTitle("移除此镜头的校准？").setMessage("原始色卡和已导出的成片会保留。")
                    .setNegativeButton("取消",null).setPositiveButton("移除",(d,i)->update(key,null)).show()),a.stretch());
            card.addView(buttons);
        }
        if(!cameras.isEmpty()) list.addView(a.label("ΔE₀₀ 表示校准前后的平均色差，越小越好。单张照片的手动开关优先。",13,MUTED));
    }
    void importChart(Uri uri) {
        ProgressDialog progress=a.progress("正在识别色卡…");
        worker.execute(()->{
            try(Engine.Source raw=new Engine.Source(a,uri,UUID.randomUUID().toString())) {
                String camera=Calibration.identity(raw.camera());
                JSONObject json=raw.chart();
                try(Cursor c=a.lib.resolver.query(uri,new String[]{OpenableColumns.DISPLAY_NAME},null,null,null)) {
                    if(c!=null && c.moveToFirst()) json.put("name",c.getString(0));
                }
                Calibration profile=new Calibration(camera,json);
                a.runOnUiThread(()->{
                    a.finishProgress(progress);
                    String key=Calibration.PREFIX+camera;
                    if(!a.prefs.contains(key)) update(key,json.toString());
                    else new AlertDialog.Builder(a).setTitle("替换同镜头的校准？")
                        .setMessage(camera+"\n"+profile.score()).setNegativeButton("取消",null)
                        .setPositiveButton("替换",(d,i)->update(key,json.toString())).show();
                });
            } catch(Exception e) {
                a.runOnUiThread(()->{a.finishProgress(progress); a.fail(e);});
            }
        });
    }
}
