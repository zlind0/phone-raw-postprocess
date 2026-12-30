package studio.prp.raw;

public class ZoomTest {
    static int failures = 0;

    static void check(boolean cond, String name) {
        if (cond) System.out.println("PASS: " + name);
        else { failures++; System.out.println("FAIL: " + name); }
    }

    static boolean near(float a, float b) { return Math.abs(a - b) < 1e-3f; }

    public static void main(String[] args) {
        Zoom z = new Zoom();
        z.layout(1000, 1000, 2000, 1000);
        check(near(z.scale, 0.5f) && near(z.zoom, 1f), "fitCenter scale/zoom");
        check(near(z.left, 0f) && near(z.top, 250f), "居中适应");

        z.transform(500f, 500f, 500f, 500f, 2f);
        check(near(z.zoom, 2f) && near(z.scale, 1f), "焦点放大 x2");
        check(z.left <= 0 && z.top <= 0
                && z.left + 2000f * z.scale >= 1000 && z.top + 1000f * z.scale >= 1000,
                "放大后图像覆盖视口");

        z.transform(300f, 300f, 300f, 300f, 0.2f);
        check(near(z.zoom, 1f), "缩小限制最小 1 倍");
        check(near(z.left, 0f) && near(z.top, 250f), "拖动/缩放后边界钳制回 fit");

        z.transform(500f, 500f, 500f, 500f, 2f);
        z.transform(500,500,-2000,4000,1);
        check(near(z.left,-1000) && near(z.top,0), "拖动到边界");
        z.layout(1000, 1000, 4000, 2000);
        check(near(z.left,-1000) && near(z.top,0), "高分辨率替换保留位置");
        check(near(z.zoom, 2f) && near(z.scale, 0.5f), "同宽高比更高分辨率保持视野");

        z.reset();
        check(near(z.zoom, 1f) && near(z.scale, 0.25f)
                && near(z.left, 0f) && near(z.top, 250f), "reset 恢复居中适应");

        z.transform(250,500,300,500,3);
        check(near(z.left,-450) && near(z.top,-250), "双指缩放跟随移动的焦点");
        z.layout(1000,800,4000,2000);
        check(near(z.left,-450) && near(z.top,-350), "面板改变高度保留画面中心");

        for (int i = 0; i < 10; i++) z.transform(500f, 500f, 500f, 500f, 3f);
        check(near(z.zoom, 8f), "最大倍数限制 8");

        z.beginSwipe(500, 400);
        z.reset();
        check(z.endSwipe(200, 400, 100) == 0, "放大时开始为0");
        z.beginSwipe(500, 400);
        check(z.endSwipe(200, 400, 100) == 1, "左滑返回1");
        z.beginSwipe(200, 400);
        check(z.endSwipe(500, 400, 100) == -1, "右滑返回-1");
        z.beginSwipe(500, 400);
        check(z.endSwipe(450, 400, 100) == 0, "不足阈值为0");
        z.beginSwipe(500, 400);
        check(z.endSwipe(500, 700, 100) == 0, "竖滑为0");
        z.beginSwipe(500, 400);
        z.cancelSwipe();
        check(z.endSwipe(200, 400, 100) == 0, "取消为0");

        System.out.println(failures == 0 ? "ALL PASSED" : failures + " FAILED");
        if (failures > 0) System.exit(1);
    }
}
