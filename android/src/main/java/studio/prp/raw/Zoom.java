package studio.prp.raw;

// Keep the same normalized image point under the viewport center when the
// panel changes height or a higher-resolution render replaces the preview.
final class Zoom {
    float left,top,scale,zoom=1;
    private int width,height;
    private float fitWidth,fitHeight,fit;

    private boolean canSwipe;
    private float downX,downY;

    void beginSwipe(float x,float y) {
        canSwipe=zoom==1;
        downX=x; downY=y;
    }
    void cancelSwipe() { canSwipe=false; }
    int endSwipe(float x,float y,float threshold) {
        if(!canSwipe || zoom!=1) return 0;
        canSwipe=false;
        float dx=x-downX,dy=y-downY;
        if(Math.abs(dx)<threshold || Math.abs(dx)<=1.5f*Math.abs(dy)) return 0;
        return dx<0?1:-1;
    }

    void layout(int w,int h,int iw,int ih) {
        if(w<=0 || h<=0 || iw<=0 || ih<=0) return;
        float x=fitWidth==0?.5f:(width*.5f-left)/(fitWidth*zoom);
        float y=fitHeight==0?.5f:(height*.5f-top)/(fitHeight*zoom);
        width=w; height=h;
        fit=Math.min((float)w/iw,(float)h/ih);
        fitWidth=iw*fit; fitHeight=ih*fit;
        position(w*.5f-x*fitWidth*zoom,h*.5f-y*fitHeight*zoom);
    }
    void transform(float oldX,float oldY,float x,float y,float factor) {
        float next=Math.max(1,Math.min(8,zoom*factor));
        float ratio=next/zoom;
        zoom=next;
        position(x+(left-oldX)*ratio,y+(top-oldY)*ratio);
    }
    void reset() {
        zoom=1;
        position(0,0);
    }
    private void position(float x,float y) {
        scale=fit*zoom;
        left=bound(x,width-fitWidth*zoom);
        top=bound(y,height-fitHeight*zoom);
    }
    private static float bound(float offset,float space) {
        return space>=0?space*.5f:Math.max(space,Math.min(0,offset));
    }
}
