package pl.aridlin.kalwer;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;

/** Diagonal cuts, a selection rail and a rising eight-step ink screen. */
final class PressDrawable extends Drawable {
    private static final int[] RANK = {0, 4, 2, 6, 1, 5, 3, 7};
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path panel = new Path();
    private final SignalDrawable.Surface surface;
    private final float density;
    private int alpha = 255;

    PressDrawable(SignalDrawable.Surface surface, float density) {
        this.surface = surface;
        this.density = density;
    }

    private void ink(int rgb) {
        paint.setColor(rgb);
        paint.setAlpha(alpha);
    }

    @Override protected void onBoundsChange(Rect bounds) {
        float w = bounds.width() / density, h = bounds.height() / density;
        float cut = Math.min(10, Math.min(w, h) / 4);
        panel.rewind();
        panel.moveTo(1, 1);
        panel.lineTo(w - cut, 1);
        panel.lineTo(w - 1, cut);
        panel.lineTo(w - 1, h - 1);
        panel.lineTo(cut, h - 1);
        panel.lineTo(1, h - cut);
        panel.close();
    }

    @Override public void draw(Canvas canvas) {
        Rect bounds = getBounds();
        if (bounds.isEmpty()) return;
        canvas.save();
        canvas.translate(bounds.left, bounds.top);
        canvas.scale(density, density);
        float w = bounds.width() / density, h = bounds.height() / density;
        boolean selected = surface == SignalDrawable.Surface.SELECTED_ROW;
        boolean brand = surface == SignalDrawable.Surface.MASTHEAD;
        boolean search = surface == SignalDrawable.Surface.SEARCH;
        paint.setStyle(Paint.Style.FILL);
        ink(selected ? 0x103923 : 0x092c1a);
        canvas.drawPath(panel, paint);
        canvas.clipPath(panel);
        if (selected || brand || search) {
            ink(0x86ee76);
            int steps = Math.max(1, (int) Math.min(72, w / 6));
            for (int i = 0; i < steps; i++) {
                for (int j = 0; j < 5; j++) {
                    if (RANK[(i + j) & 7] * steps < 8 * (steps - i))
                        canvas.drawRect(w - 2*i - 2, j*2, w - 2*i, j*2 + 2, paint);
                }
            }
            if (selected) canvas.drawRect(0, 0, 5, h, paint);
            if (brand) {
                canvas.save();
                canvas.translate(16, h / 2 - 7);
                canvas.skew(-.42f, 0);
                for (int i = 0; i < 3; i++)
                    canvas.drawRect(i * 7, 0, i * 7 + 5, 14, paint);
                canvas.restore();
            }
        }
        ink(selected || search ? 0x86ee76 : 0x216c41);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(selected ? 4 : 2);
        canvas.drawPath(panel, paint);
        canvas.restore();
    }

    @Override public void setAlpha(int value) { alpha = value; invalidateSelf(); }
    @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); invalidateSelf(); }
    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
}
