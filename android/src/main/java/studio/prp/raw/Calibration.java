package studio.prp.raw;

import android.content.SharedPreferences;
import org.json.JSONObject;
import java.util.*;

// The camera key comes from core metadata, never from the filename or the
// orientation. Cached camera strings retain the source focal length.
final class Calibration {
    static final String PREFIX="lensChart:";
    // Existing camera strings are "model / lens / focal mm".
    static String identity(String camera) {
        if(camera==null) return null;
        int first=camera.indexOf(" / "),last=camera.lastIndexOf(" / ");
        if(first<=0 || last<=first+3) return camera;
        return camera.substring(0,last);
    }
    static void migrate(SharedPreferences prefs) {
        if(prefs.getBoolean("lensChartMigrated",false)) return;
        SharedPreferences.Editor editor=prefs.edit();
        Map<String,?> all=prefs.getAll();
        Set<String> seen=new HashSet<>();
        for(String key:new TreeSet<>(all.keySet())) {
            if(!key.startsWith("chart:")) continue;
            String target=PREFIX+identity(key.substring("chart:".length()));
            if(seen.add(target) && !all.containsKey(target))
                editor.putString(target,prefs.getString(key,null));
        }
        // Preserve legacy entries for older installations.
        editor.putBoolean("lensChartMigrated",true).apply();
    }
    final String camera;
    final float[] matrix,neutral;
    final double before,after;
    final boolean automatic;
    final String name;

    Calibration(String camera,JSONObject json) throws Exception {
        this.camera=camera;
        matrix=Engine.values(json.getJSONArray("matrix"));
        neutral=Engine.values(json.getJSONArray("neutral"));
        if(json.optInt("version")!=5 || matrix.length!=9 || neutral.length!=3)
            throw new IllegalArgumentException("请重新导入此镜头的色卡");
        before=json.getDouble("before");
        after=json.getDouble("after");
        automatic=json.optBoolean("automatic",after<before);
        name=json.optString("name","24 色校准");
    }
    String score() { return String.format(Locale.ROOT,"ΔE₀₀   %.2f  →  %.2f",before,after); }
    static List<String> cameras(SharedPreferences prefs) {
        List<String> keys=new ArrayList<>();
        for(String key:prefs.getAll().keySet())
            if(key.startsWith(PREFIX)) keys.add(key.substring(PREFIX.length()));
        Collections.sort(keys);
        return keys;
    }
    static Calibration find(SharedPreferences prefs,String camera) throws Exception {
        String json=prefs.getString(PREFIX+camera,null);
        return json==null?null:new Calibration(camera,new JSONObject(json));
    }

    static final class Edit {
        final String camera;
        final Calibration profile;
        final float[] values;
        // Null means follow the manager's default, including future changes.
        Boolean enabled;
        boolean useNeutral;

        Edit(SharedPreferences prefs,String key,String camera,float[] values) throws Exception {
            this.camera=camera;
            this.values=values;
            profile=find(prefs,camera);
            if(prefs.contains("matrix:"+key)) enabled=prefs.getBoolean("matrix:"+key,false);
            useNeutral=prefs.getBoolean("neutral:"+key,false);
            // Older edits saved only the resolved floats. Keep explicit positive
            // choices, but an identity matrix used to be the uncalibrated default.
            if(!prefs.contains("recipe:"+key)) {
                float[] base=Engine.defaults();
                for(int i=14;i<23;i++) if(values[i]!=base[i]) enabled=true;
                for(int i=28;i<31;i++) if(values[i]!=1) useNeutral=true;
            }
            apply();
        }
        boolean active() { return profile!=null && (enabled==null?profile.automatic:enabled); }
        void apply() {
            float[] base=Engine.defaults();
            if(active()) System.arraycopy(profile.matrix,0,values,14,9);
            else System.arraycopy(base,14,values,14,9);
            if(profile!=null && useNeutral) System.arraycopy(profile.neutral,0,values,28,3);
            else System.arraycopy(base,28,values,28,3);
        }
        void save(SharedPreferences prefs,String key) throws Exception {
            apply();
            SharedPreferences.Editor e=prefs.edit().putBoolean("recipe:"+key,true)
                    .putBoolean("neutral:"+key,useNeutral);
            if(enabled==null) e.remove("matrix:"+key);
            else e.putBoolean("matrix:"+key,enabled);
            // Keep user adjustments separate from the replaceable lens profile.
            float[] plain=values.clone(),base=Engine.defaults();
            System.arraycopy(base,14,plain,14,9);
            System.arraycopy(base,28,plain,28,3);
            e.putString("edit"+key,new org.json.JSONArray(plain).toString()).apply();
        }
    }
}
