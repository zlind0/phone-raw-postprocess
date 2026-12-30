package studio.prp.raw;

import android.content.Context;
import android.graphics.Matrix;
import android.graphics.drawable.Drawable;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.widget.ImageView;
import java.util.function.IntConsumer;

final class ZoomImage extends ImageView {
    private final Zoom view=new Zoom();
    private final Matrix matrix=new Matrix();
    private final GestureDetector taps;
    private final Runnable changed;
    private final IntConsumer swipe;
    private final float swipeDistance;
    private float lastX,lastY,lastSpan;

    ZoomImage(Context context,Runnable changed,IntConsumer swipe) {
        super(context);
        this.changed=changed;
        this.swipe=swipe;
        swipeDistance=56*getResources().getDisplayMetrics().density;
        setScaleType(ScaleType.MATRIX);
        taps=new GestureDetector(context,new GestureDetector.SimpleOnGestureListener() {
            @Override public boolean onDown(MotionEvent e) { return true; }
            @Override public boolean onDoubleTap(MotionEvent e) {
                view.cancelSwipe();
                toggle(e.getX(),e.getY());
                return true;
            }
        });
        taps.setIsLongpressEnabled(false);
    }
    boolean enlarged() { return view.zoom>1; }
    private void toggle(float x,float y) {
        if(enlarged()) view.reset();
        else view.transform(x,y,x,y,3);
        apply();
        changed.run();
    }
    @Override public void setImageDrawable(Drawable drawable) {
        super.setImageDrawable(drawable);
        if(view!=null) fit();
    }
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH) {
        super.onSizeChanged(w,h,oldW,oldH);
        fit();
    }
    private void fit() {
        Drawable d=getDrawable();
        if(d==null) return;
        view.layout(getWidth(),getHeight(),d.getIntrinsicWidth(),d.getIntrinsicHeight());
        apply();
    }
    private void apply() {
        matrix.setScale(view.scale,view.scale);
        matrix.postTranslate(view.left,view.top);
        setImageMatrix(matrix);
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        int action=e.getActionMasked();
        if(action==MotionEvent.ACTION_DOWN) view.beginSwipe(e.getX(),e.getY());
        // A pinch ending at fit must never turn into a swipe on the last finger.
        if(action==MotionEvent.ACTION_POINTER_DOWN) view.cancelSwipe();
        taps.onTouchEvent(e);
        if(action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_CANCEL) {
            int step=action==MotionEvent.ACTION_UP?view.endSwipe(e.getX(),e.getY(),swipeDistance):0;
            if(step!=0) swipe.accept(step);
            else changed.run();
            return true;
        }
        // Rebase the focus when a finger joins or leaves, without moving the image.
        int skip=action==MotionEvent.ACTION_POINTER_UP?e.getActionIndex():-1;
        int first=skip==0?1:0, second=skip==0 || skip==1?2:1;
        float x=e.getX(first),y=e.getY(first),span=0;
        if(second<e.getPointerCount()) {
            float dx=e.getX(second)-x,dy=e.getY(second)-y;
            span=(float)Math.hypot(dx,dy);
            x+=dx*.5f; y+=dy*.5f;
        }
        if(action==MotionEvent.ACTION_MOVE) {
            view.transform(lastX,lastY,x,y,lastSpan>0 && span>0?span/lastSpan:1);
            apply();
        }
        lastX=x; lastY=y; lastSpan=span;
        return true;
    }
}
