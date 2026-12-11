package pl.aridlin.kalwer;

import android.animation.ValueAnimator;
import android.view.View;
import android.view.animation.PathInterpolator;

final class LauncherMotion {
    private static final PathInterpolator OPEN = new PathInterpolator(.18f, .80f, .22f, 1f);

    private LauncherMotion() {}

    static void enter(View view, float dx, float dy, float scale, long delay, long duration) {
        if (!ValueAnimator.areAnimatorsEnabled()) return;
        float density = view.getResources().getDisplayMetrics().density;
        view.animate().cancel();
        view.setTranslationX(dx * density);
        view.setTranslationY(dy * density);
        view.setScaleX(scale);
        view.setScaleY(scale);
        view.setAlpha(0f);
        view.animate().translationX(0).translationY(0).scaleX(1).scaleY(1).alpha(1)
                .setStartDelay(delay).setDuration(duration).setInterpolator(OPEN).start();
    }
}
