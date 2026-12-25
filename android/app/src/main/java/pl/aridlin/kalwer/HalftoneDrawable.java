package pl.aridlin.kalwer;

import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.util.LruCache;
import android.view.View;

/** Repeated alpha tile: one GPU fill, no screen-sized bitmap, layer, or frame loop. */
final class HalftoneDrawable extends Drawable {
    private static final LruCache<String, Bitmap> TILES = new LruCache<>(24);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF bounds = new RectF();
    private final float radius, stroke;
    private final int tileSize;
    private final int[] location = new int[2];
    private final Matrix phase = new Matrix();
    private View anchor;
    private final boolean signalPopup;
    private final float density;
    private int phaseX = Integer.MIN_VALUE, phaseY = Integer.MIN_VALUE;

    HalftoneDrawable anchor(View view) { anchor = view; return this; }

    HalftoneDrawable(int color,int outline,float density,float radiusDp){this(color,outline,density,radiusDp,false);}
    HalftoneDrawable(int color, int outline, float density, float radiusDp,boolean popup) {
        int mode=popup?Appearance.popupMode:Appearance.mode;boolean keep=popup?Appearance.popupHalftone:Appearance.keepHalftone;
        color=Appearance.tint(color);outline=Appearance.tint(outline);
        this.density = density;
        signalPopup = popup && Appearance.theme == Appearance.SIGNAL_GEOMETRY;
        radius = signalPopup || Appearance.theme == Appearance.DITHER_PRESS ? 0 : radiusDp * density;
        stroke = outline == Color.TRANSPARENT ? 0 : density;
        int size = Math.max(4, Math.round(8 * density));
        tileSize = size;
        String key = color + ":" + size+":"+mode+":"+keep;
        Bitmap tile = TILES.get(key);
        if (tile == null) {
            tile = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(tile);
            // The requested alpha is the dot opacity, never boosted to 255.
            // Even opaque panel colors retain a little background visibility.
            int dotAlpha = Math.min(Color.alpha(color), 242);
            int gapAlpha = (mode==0 || keep)?Math.round(dotAlpha * .4f):dotAlpha;
            int rgb = color & 0x00ffffff;
            canvas.drawColor((gapAlpha << 24) | rgb);
            Paint dot = new Paint(Paint.ANTI_ALIAS_FLAG);
            dot.setColor((dotAlpha << 24) | rgb);
            // SRC preserves the requested alpha instead of compositing it onto the low-alpha base.
            dot.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.SRC));
            if((mode==0 || keep))canvas.drawCircle(size * .5f, size * .5f, size * .399f, dot);
            TILES.put(key, tile);
        }
        fill.setShader(new BitmapShader(tile, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT));
        edge.setColor(outline); edge.setStyle(Paint.Style.STROKE); edge.setStrokeWidth(stroke);
    }
    @Override protected void onBoundsChange(Rect b) {
        bounds.set(b.left + stroke / 2, b.top + stroke / 2, b.right - stroke / 2, b.bottom - stroke / 2);
    }
    @Override public void draw(Canvas canvas) {
        if (anchor != null) {
            anchor.getLocationInWindow(location);
            int x = Math.floorMod(location[0], tileSize), y = Math.floorMod(location[1], tileSize);
            if (x != phaseX || y != phaseY) {
                phaseX = x; phaseY = y;
                phase.setTranslate(-x, -y); fill.getShader().setLocalMatrix(phase);
            }
        }
        canvas.drawRoundRect(bounds, radius, radius, fill);
        if (signalPopup) {
            int alpha = edge.getAlpha();
            edge.setStyle(Paint.Style.FILL);
            edge.setColor(SignalDrawable.RED);
            edge.setAlpha(alpha);
            canvas.drawRect(bounds.left, bounds.top,
                    Math.min(bounds.right, bounds.left + 92 * density), bounds.top + 2 * density, edge);
            edge.setColor(Appearance.SIGNAL_CREAM);
            edge.setAlpha(alpha);
            canvas.drawRect(bounds.left, bounds.top + 2 * density, bounds.left + 2 * density, bounds.bottom, edge);
        } else if (stroke > 0) {
            canvas.drawRoundRect(bounds, radius, radius, edge);
        }
    }
    @Override public void setAlpha(int alpha) { fill.setAlpha(alpha); edge.setAlpha(alpha); invalidateSelf(); }
    @Override public void setColorFilter(ColorFilter filter) { fill.setColorFilter(filter); invalidateSelf(); }
    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
}
