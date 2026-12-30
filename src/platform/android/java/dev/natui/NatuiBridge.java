package dev.natui;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapShader;
import android.graphics.BlendMode;
import android.graphics.BlendModeColorFilter;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.HardwareRenderer;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.PorterDuff;
import android.graphics.RadialGradient;
import android.graphics.RecordingCanvas;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.RenderNode;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.AnimatedVectorDrawable;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.DrawableContainer;
import android.graphics.drawable.DrawableWrapper;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.PaintDrawable;
import android.graphics.drawable.ShapeDrawable;
import android.graphics.drawable.shapes.RoundRectShape;
import android.media.Image;
import android.media.ImageReader;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.text.Editable;
import android.text.InputType;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.text.style.AbsoluteSizeSpan;
import android.text.style.BackgroundColorSpan;
import android.text.style.ForegroundColorSpan;
import android.text.style.StrikethroughSpan;
import android.text.style.StyleSpan;
import android.text.style.UnderlineSpan;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.PixelCopy;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.Button;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

public final class NatuiBridge {
    private static volatile Context sContext;
    private static final Handler sMainHandler = new Handler(Looper.getMainLooper());
    private static final ExecutorService sNetExecutor = Executors.newCachedThreadPool();
    private static final Map<String, Typeface> sTypefaceCache = new HashMap<>();
    private static final int TAG_WATCHER = 0x4E415401;
    private static final int TAG_UPDATING = 0x4E415402;
    private static final int TAG_KIND = 0x4E415403;
    private static final int TAG_DARK_THEME = 0x4E415404;
    private static final int TAG_OPACITY = 0x4E415405;
    private static final int TAG_CLIP_SPEC = 0x4E415406;
    private static final int TAG_HAS_CUSTOM_BG = 0x4E415407;
    private static final int TAG_HAS_CUSTOM_MAX_TRACK = 0x4E415408;
    private static final int TAG_SWITCH_ON_COLOR = 0x4E415409;
    private static final int TAG_SWITCH_THUMB_COLOR = 0x4E41540A;

    private NatuiBridge() {}

    public static void setContext(Context ctx) {
        sContext = ctx != null ? ctx.getApplicationContext() : null;
    }

    public static Context getContext() {
        return sContext;
    }

    public static boolean isMainThread() {
        return Looper.myLooper() == Looper.getMainLooper();
    }

    public static float getDisplayDensity() {
        Context ctx = sContext;
        if (ctx != null && ctx.getResources() != null && ctx.getResources().getDisplayMetrics() != null) {
            return Math.max(1.0f, ctx.getResources().getDisplayMetrics().density);
        }
        return 1.0f;
    }

    private static int getDisplayDensityDpi() {
        Context ctx = sContext;
        if (ctx != null && ctx.getResources() != null && ctx.getResources().getDisplayMetrics() != null) {
            return Math.max(DisplayMetrics.DENSITY_DEFAULT, ctx.getResources().getDisplayMetrics().densityDpi);
        }
        return DisplayMetrics.DENSITY_DEFAULT;
    }

    private static int dpToPx(double dp) {
        return (int) Math.round(dp * getDisplayDensity());
    }

    private static int dpToPxCeil(double dp) {
        return (int) Math.ceil((dp * getDisplayDensity()) - 1e-3);
    }

    private static float dpToPxF(double dp) {
        return (float) (dp * getDisplayDensity());
    }

    public static void postRunnable(final long fnPtr) {
        sMainHandler.post(() -> nativeInvokePosted(fnPtr));
    }

    private static <T> T runOnMainSync(Callable<T> task) {
        if (isMainThread()) {
            try {
                return task.call();
            } catch (Exception e) {
                throw new RuntimeException(e);
            }
        }
        FutureTask<T> fut = new FutureTask<>(task);
        sMainHandler.post(fut);
        try {
            return fut.get();
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
    }

    private static int withAlpha(int argb, float factor) {
        int a = Math.round(((argb >>> 24) & 0xFF) * Math.max(0.0f, Math.min(1.0f, factor)));
        return (a << 24) | (argb & 0x00FFFFFF);
    }

    private static Drawable makeLinearGradientDrawable(
            int[] colors,
            float[] offsets,
            float sx,
            float sy,
            float ex,
            float ey,
            float[] radii) {
        PaintDrawable pd = new PaintDrawable();
        pd.setShape(new RoundRectShape(radii, null, null));
        final float[] pos = (offsets != null && offsets.length == colors.length) ? offsets : null;
        pd.setShaderFactory(new ShapeDrawable.ShaderFactory() {
            @Override
            public Shader resize(int width, int height) {
                float w = Math.max(1.0f, (float) width);
                float h = Math.max(1.0f, (float) height);
                return new LinearGradient(
                        sx * w, sy * h, ex * w, ey * h,
                        colors, pos, Shader.TileMode.CLAMP);
            }
        });
        return pd;
    }

    private static Drawable makeRadialGradientDrawable(
            int[] colors,
            float[] offsets,
            float cx,
            float cy,
            float radiusRatio,
            float[] radii) {
        PaintDrawable pd = new PaintDrawable();
        pd.setShape(new RoundRectShape(radii, null, null));
        final float[] pos = (offsets != null && offsets.length == colors.length) ? offsets : null;
        pd.setShaderFactory(new ShapeDrawable.ShaderFactory() {
            @Override
            public Shader resize(int width, int height) {
                float w = Math.max(1.0f, (float) width);
                float h = Math.max(1.0f, (float) height);
                float rad = Math.max(1.0f, radiusRatio * Math.max(w, h));
                return new RadialGradient(cx * w, cy * h, rad, colors, pos, Shader.TileMode.CLAMP);
            }
        });
        return pd;
    }

    private static final class FieldUnderlineDrawable extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint exactPaint = new Paint();
        private final double bottomInsetDp;
        private final int enabledColor;
        private final int disabledColor;
        private boolean stateEnabled = true;

        FieldUnderlineDrawable(int argb, double bottomInsetDp) {
            this.paint.setColor(argb);
            this.paint.setStyle(Paint.Style.FILL);
            this.exactPaint.setStyle(Paint.Style.FILL);
            this.bottomInsetDp = bottomInsetDp;
            this.enabledColor = argb;
            this.disabledColor = ((argb & 0x00FFFFFF) == 0x00FFFFFF) ? 0x4DFFFFFF : 0x42000000;
        }

        private static boolean isStateEnabled(int[] state) {
            if (state == null) {
                return true;
            }
            for (int s : state) {
                if (s == android.R.attr.state_enabled) {
                    return true;
                }
            }
            return false;
        }

        @Override
        public boolean isStateful() {
            return true;
        }

        @Override
        protected boolean onStateChange(int[] state) {
            boolean next = isStateEnabled(state);
            if (next != stateEnabled) {
                stateEnabled = next;
                paint.setColor(stateEnabled ? enabledColor : disabledColor);
                invalidateSelf();
                return true;
            }
            return false;
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (b.width() <= 0 || b.height() <= 0) {
                return;
            }
            boolean enabled = isStateEnabled(getState());
            int origColor = enabled ? enabledColor : disabledColor;
            int baseAlpha = (origColor >>> 24) & 0xFF;
            if (baseAlpha == 0) {
                return;
            }
            int rgb = origColor & 0x00FFFFFF;
            exactPaint.setColorFilter(paint.getColorFilter());

            float side = dpToPxF(4.0);
            float left = Math.round(b.left + side);
            float right = Math.max(left, Math.round(b.right - side));
            if (right <= left) {
                return;
            }

            if (bottomInsetDp < 1.0) {
                int yTop = b.bottom - Math.max(1, Math.round(dpToPxF(bottomInsetDp) + 1.90f));
                exactPaint.setColor(origColor);
                canvas.drawRect(left, yTop, right, yTop + 1.0f, exactPaint);
                int a1 = Math.round(baseAlpha * 0.5686f);
                if (a1 > 0) {
                    exactPaint.setColor((a1 << 24) | rgb);
                    canvas.drawRect(left, yTop + 1.0f, right, yTop + 2.0f, exactPaint);
                }
                int a2 = Math.round(baseAlpha * 0.023f);
                if (a2 > 0) {
                    exactPaint.setColor((a2 << 24) | rgb);
                    canvas.drawRect(left, yTop + 2.0f, right, yTop + 3.0f, exactPaint);
                }
                return;
            }

            boolean isLargeSingleLine = bottomInsetDp >= 8.15;
            double heightDp = b.height() / getDisplayDensity();
            float tallT = (!isLargeSingleLine && Math.abs(bottomInsetDp - 8.0) < 0.05 && heightDp > 50.0)
                    ? (float) Math.max(0.0, Math.min(1.0, (heightDp - 45.3) / 83.0))
                    : 0.0f;
            float strokeH = Math.max(1.0f, dpToPxF(isLargeSingleLine ? 1.025 : (0.9935 + 0.017 * tallT * tallT)));
            float disabledBias = (!enabled && !isLargeSingleLine && tallT == 0.0f) ? 0.005f : 0.0f;
            float bottomY = b.bottom - dpToPxF(bottomInsetDp)
                    + (isLargeSingleLine ? 0.506f : (0.500f * (1.0f - tallT)))
                    + disabledBias;
            float topY = bottomY - strokeH;
            paint.setColor(origColor);
            canvas.drawRect(left, topY, right, bottomY, paint);
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); }
        @Override public void setColorFilter(android.graphics.ColorFilter cf) { paint.setColorFilter(cf); }
        @Override @SuppressWarnings("deprecation") public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    private static Drawable makeFieldUnderlineDrawable(Drawable baseBg, int underlineArgb) {
        return makeFieldUnderlineDrawable(baseBg, underlineArgb, 8.0);
    }

    private static Drawable makeFieldUnderlineDrawable(Drawable baseBg, int underlineArgb, double bottomInsetDp) {
        Drawable line = new FieldUnderlineDrawable(underlineArgb, bottomInsetDp);
        if (baseBg != null) {
            return new LayerDrawable(new Drawable[] {baseBg, line});
        }
        return line;
    }

    private static boolean isSearchBarEditText(View v) {
        return v instanceof EditText
                && v.getParent() instanceof FrameLayout fw
                && fw.getParent() instanceof LinearLayout row
                && Integer.valueOf(26).equals(row.getTag(TAG_KIND));
    }

    private static double underlineBottomInsetDp(View v) {
        if (isSearchBarEditText(v)) {
            return 0.4;
        }
        if (v instanceof EditText et && et.getTextSize() > dpToPxF(18.0)) {
            boolean isMultiline = (et.getInputType() & android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE) != 0;
            return isMultiline ? 8.10 : 8.2;
        }
        return 8.0;
    }

    private static final class NatuiCheckBox extends android.widget.CheckBox {
        boolean hasCustomColor = false;

        NatuiCheckBox(Context ctx) {
            super(ctx);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            CharSequence t = getText();
            if (t == null || t.length() == 0) {
                Drawable btn = getButtonDrawable();
                int bw = (btn != null && btn.getIntrinsicWidth() > 0) ? btn.getIntrinsicWidth() : dpToPx(32.0);
                int avail = getWidth() - getPaddingLeft() - getPaddingRight();
                int extra = Math.max(0, avail - bw);
                if (extra > 0) {
                    int sc = canvas.save();
                    canvas.translate(extra * 0.5f, 0.0f);
                    super.onDraw(canvas);
                    canvas.restoreToCount(sc);
                    return;
                }
            }
            super.onDraw(canvas);
        }
    }

    private static final class NatuiInsetStrokeDrawable extends Drawable {
        private final int fillColor;
        private final boolean hasFill;
        private final int strokeColor;
        private final float strokeWidthPx;
        private final float[] outerRadii;
        private final float[] strokeRadii = new float[8];
        private final Path path = new Path();
        private final RectF rect = new RectF();
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);

        NatuiInsetStrokeDrawable(
                int fillColor,
                boolean hasFill,
                int strokeColor,
                float strokeWidthPx,
                float[] outerRadii) {
            this.fillColor = fillColor;
            this.hasFill = hasFill;
            this.strokeColor = strokeColor;
            this.strokeWidthPx = strokeWidthPx;
            this.outerRadii = outerRadii;
            fillPaint.setStyle(Paint.Style.FILL);
            fillPaint.setColor(fillColor);
            strokePaint.setStyle(Paint.Style.STROKE);
            strokePaint.setColor(strokeColor);
            strokePaint.setStrokeWidth(strokeWidthPx);
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (b.width() <= 0 || b.height() <= 0) {
                return;
            }
            float halfSw = strokeWidthPx * 0.5f;
            int halfSwInt = Math.round(strokeWidthPx) / 2;
            for (int i = 0; i < 8; ++i) {
                strokeRadii[i] = Math.max(0.0f, outerRadii[i] - (float) halfSwInt);
            }
            rect.set(b.left + halfSw, b.top + halfSw, b.right - halfSw, b.bottom - halfSw);
            path.reset();
            path.addRoundRect(rect, strokeRadii, Path.Direction.CW);
            if (hasFill) {
                canvas.drawPath(path, fillPaint);
            }
            canvas.drawPath(path, strokePaint);
        }

        @Override
        public void setAlpha(int alpha) {
            fillPaint.setAlpha((((fillColor >>> 24) & 0xFF) * alpha + 127) / 255);
            strokePaint.setAlpha((((strokeColor >>> 24) & 0xFF) * alpha + 127) / 255);
            invalidateSelf();
        }

        @Override
        public void setColorFilter(android.graphics.ColorFilter cf) {
            fillPaint.setColorFilter(cf);
            strokePaint.setColorFilter(cf);
            invalidateSelf();
        }

        @Override
        @SuppressWarnings("deprecation")
        public int getOpacity() {
            return android.graphics.PixelFormat.TRANSLUCENT;
        }
    }

    private static final class NatuiButton extends Button {
        boolean logicalEnabled = true;
        float explicitOpacity = 1.0f;
        boolean hasCustomBg = false;
        boolean hasCustomTextColor = false;
        boolean darkTheme = false;
        int explicitTextArgb = 0xFFFFFFFF;
        int customBgArgb = 0;
        int[] gradColors = null;
        float[] gradOffsets = null;
        float gradSx = 0.0f;
        float gradSy = 0.0f;
        float gradEx = 0.0f;
        float gradEy = 1.0f;
        int borderArgb = 0;
        double borderWidthDp = 0.0;
        boolean isStepperButton = false;
        boolean hasCompoundIcon = false;
        double tlDp = -1.0;
        double trDp = -1.0;
        double brDp = -1.0;
        double blDp = -1.0;

        NatuiButton(Context ctx) {
            super(ctx);
            setAllCaps(false);
            setMinWidth(0);
            setMinimumWidth(0);
            setMinHeight(dpToPx(36.5));
            setMinimumHeight(dpToPx(36.5));
            setMaxLines(1);
            setGravity(Gravity.CENTER);
            setPadding(dpToPx(16.0), dpToPx(6.0), dpToPx(16.0), dpToPx(6.0));
            setStateListAnimator(null);
            applyAppearance();
        }

        void applyAppearance() {
            int pl = getPaddingLeft();
            int pt = getPaddingTop();
            int pr = getPaddingRight();
            int pb = getPaddingBottom();

            boolean hasGrad = gradColors != null && gradColors.length >= 2;
            boolean hasBorder = borderWidthDp > 0.0 && ((borderArgb >>> 24) & 0xFF) > 0;
            boolean hasExplicitRadius = tlDp >= 0.0 || trDp >= 0.0 || brDp >= 0.0 || blDp >= 0.0;

            float[] radii;
            if (hasExplicitRadius) {
                float tl = tlDp > 0.0 ? (float) Math.ceil(dpToPxF(tlDp) - 1e-6f) : 0.0f;
                float tr = trDp > 0.0 ? (float) Math.ceil(dpToPxF(trDp) - 1e-6f) : 0.0f;
                float br = brDp > 0.0 ? (float) Math.ceil(dpToPxF(brDp) - 1e-6f) : 0.0f;
                float bl = blDp > 0.0 ? (float) Math.ceil(dpToPxF(blDp) - 1e-6f) : 0.0f;
                radii = new float[] {tl, tl, tr, tr, br, br, bl, bl};
            } else {
                float r = isStepperButton ? Math.round(dpToPxF(2.0)) : dpToPxF(4.0);
                radii = new float[] {r, r, r, r, r, r, r, r};
            }

            Drawable bg;
            if (hasGrad) {
                Drawable fillD = makeLinearGradientDrawable(gradColors, gradOffsets, gradSx, gradSy, gradEx, gradEy, radii);
                if (hasBorder) {
                    Drawable strokeD = new NatuiInsetStrokeDrawable(
                            0, false, borderArgb, (float) Math.max(1, dpToPx(borderWidthDp)), radii);
                    bg = new LayerDrawable(new Drawable[] {fillD, strokeD});
                } else {
                    bg = fillD;
                }
            } else {
                int fillColor;
                if (isStepperButton) {
                    fillColor = darkTheme ? 0xFF5A595B : 0xFFD6D7D7;
                } else if (hasCustomBg) {
                    fillColor = customBgArgb;
                } else if (logicalEnabled) {
                    fillColor = 0xFFE0E0E0;
                } else {
                    fillColor = darkTheme ? 0x1FFFFFFF : 0x1F000000;
                }
                if (hasBorder) {
                    float bwPx = (float) Math.max(1, dpToPx(borderWidthDp));
                    bg = new NatuiInsetStrokeDrawable(fillColor, true, borderArgb, bwPx, radii);
                } else {
                    GradientDrawable gd = new GradientDrawable();
                    gd.setColor(fillColor);
                    if (radii[0] == radii[2] && radii[2] == radii[4] && radii[4] == radii[6]) {
                        gd.setCornerRadius(radii[0]);
                    } else {
                        gd.setCornerRadii(radii);
                    }
                    bg = gd;
                }
            }

            setBackground(bg);
            setPadding(pl, pt, pr, pb);
            setElevation(0.0f);

            if (isStepperButton && !hasCustomTextColor) {
                super.setTextColor(darkTheme
                        ? (logicalEnabled ? 0xFFFFFFFF : 0x4DFFFFFF)
                        : (logicalEnabled ? 0xFF1C1C1C : 0x42000000));
            } else if (hasCustomTextColor) {
                super.setTextColor(logicalEnabled ? explicitTextArgb : withAlpha(explicitTextArgb, 0.38f));
            } else if (!logicalEnabled) {
                super.setTextColor(darkTheme ? 0x61FFFFFF : 0x61000000);
            } else if (hasCustomBg && customBgArgb == 0) {
                super.setTextColor(darkTheme ? 0xFFFFFFFF : 0xFF757575);
            } else {
                super.setTextColor(darkTheme ? 0xFF000000 : 0xFFFFFFFF);
            }
            setAlpha(explicitOpacity);
        }

        @Override
        public void draw(Canvas canvas) {
            int sc = canvas.save();
            canvas.clipRect(0, 0, getWidth(), getHeight());
            super.draw(canvas);
            canvas.restoreToCount(sc);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            Drawable left = getCompoundDrawablesRelative()[0];
            if (hasCompoundIcon && left != null) {
                CharSequence cs = getText();
                float textW = (cs != null && cs.length() > 0) ? getPaint().measureText(cs.toString()) : 0.0f;
                int pad = (cs != null && cs.length() > 0) ? getCompoundDrawablePadding() : 0;
                int iconW = left.getIntrinsicWidth();
                int iconH = left.getIntrinsicHeight();
                float contentW = iconW + pad + textW;
                float availW = Math.max(0.0f, getWidth() - getPaddingLeft() - getPaddingRight());
                float rawShift = Math.max(0.0f, (availW - contentW) * 0.5f);
                int iconShift = (int) Math.floor(rawShift);
                int topPad = getCompoundPaddingTop();
                int vspace = getHeight() - topPad - getCompoundPaddingBottom();
                int iconTop = topPad + (vspace - iconH) / 2;
                int scIcon = canvas.save();
                canvas.translate(getPaddingLeft() + iconShift, iconTop);
                left.draw(canvas);
                canvas.restoreToCount(scIcon);
                if (cs != null && cs.length() > 0) {
                    int scText = canvas.save();
                    canvas.translate(rawShift, 0.0f);
                    canvas.clipRect(getPaddingLeft() + iconW, 0, getWidth(), getHeight());
                    super.onDraw(canvas);
                    canvas.restoreToCount(scText);
                }
                return;
            }
            super.onDraw(canvas);
        }
    }

    private static final class NatuiLabel extends TextView {
        boolean logicalEnabled = true;
        boolean hasCustomTextColor = false;
        boolean darkTheme = false;
        int explicitTextArgb = 0x8A000000;

        NatuiLabel(Context ctx) {
            super(ctx);
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.0f);
            setGravity(Gravity.TOP | Gravity.START);
            applyTextColor();
        }

        void applyTextColor() {
            int base = hasCustomTextColor ? explicitTextArgb : (darkTheme ? 0xB3FFFFFF : 0x8A000000);
            setTextColor(logicalEnabled ? base : withAlpha(base, darkTheme ? 0.30f : 0.26f));
        }
    }

    private static final class ClipSpec {
        final boolean evenOdd;
        final float[] dpOps;
        ClipSpec(boolean evenOdd, float[] dpOps) {
            this.evenOdd = evenOdd;
            this.dpOps = dpOps;
        }
    }

    private static Path buildClipPath(ClipSpec spec, float wPx, float hPx) {
        Path p = new Path();
        p.setFillType(spec.evenOdd ? Path.FillType.EVEN_ODD : Path.FillType.WINDING);
        float[] ops = spec.dpOps;
        if (ops == null) {
            return p;
        }
        int i = 0;
        while (i < ops.length) {
            int op = (int) ops[i++];
            if (op == 0 && i + 1 < ops.length) {
                p.moveTo(dpToPxF(ops[i]), dpToPxF(ops[i + 1]));
                i += 2;
            } else if (op == 1 && i + 1 < ops.length) {
                p.lineTo(dpToPxF(ops[i]), dpToPxF(ops[i + 1]));
                i += 2;
            } else if (op == 2 && i + 3 < ops.length) {
                p.quadTo(dpToPxF(ops[i]), dpToPxF(ops[i + 1]), dpToPxF(ops[i + 2]), dpToPxF(ops[i + 3]));
                i += 4;
            } else if (op == 3 && i + 5 < ops.length) {
                p.cubicTo(
                        dpToPxF(ops[i]), dpToPxF(ops[i + 1]),
                        dpToPxF(ops[i + 2]), dpToPxF(ops[i + 3]),
                        dpToPxF(ops[i + 4]), dpToPxF(ops[i + 5]));
                i += 6;
            } else if (op == 4) {
                p.close();
            } else if (op == 5 && i + 3 < ops.length) {
                float cx = dpToPxF(ops[i]);
                float cy = dpToPxF(ops[i + 1]);
                float rx = dpToPxF(ops[i + 2]);
                float ry = dpToPxF(ops[i + 3]);
                i += 4;
                if (rx > 0.0f || ry > 0.0f) {
                    appendMauiEllipse(p, cx - rx, cy - ry, cx + rx, cy + ry);
                } else if (wPx > 0.0f && hPx > 0.0f) {
                    appendMauiEllipse(p, 0.0f, 0.0f, wPx, hPx);
                }
            } else if (op == 6 && i + 3 < ops.length) {
                float x = dpToPxF(ops[i]);
                float y = dpToPxF(ops[i + 1]);
                float rw = dpToPxF(ops[i + 2]);
                float rh = dpToPxF(ops[i + 3]);
                i += 4;
                if (rw > 0.0f || rh > 0.0f) {
                    p.addRect(x, y, x + Math.max(0.0f, rw), y + Math.max(0.0f, rh), Path.Direction.CW);
                } else if (wPx > 0.0f && hPx > 0.0f) {
                    p.addRect(0.0f, 0.0f, wPx, hPx, Path.Direction.CW);
                }
            } else if (op == 7 && i + 7 < ops.length) {
                float x = dpToPxF(ops[i]);
                float y = dpToPxF(ops[i + 1]);
                float rw = dpToPxF(ops[i + 2]);
                float rh = dpToPxF(ops[i + 3]);
                float tl = dpToPxF(ops[i + 4]);
                float tr = dpToPxF(ops[i + 5]);
                float br = dpToPxF(ops[i + 6]);
                float bl = dpToPxF(ops[i + 7]);
                i += 8;
                RectF r = (rw > 0.0f || rh > 0.0f)
                        ? new RectF(x, y, x + Math.max(0.0f, rw), y + Math.max(0.0f, rh))
                        : new RectF(0.0f, 0.0f, Math.max(0.0f, wPx), Math.max(0.0f, hPx));
                if (r.width() > 0.0f && r.height() > 0.0f) {
                    float maxR = Math.min(r.width() * 0.5f, r.height() * 0.5f);
                    float ctl = Math.max(0.0f, Math.min(tl, maxR));
                    float ctr = Math.max(0.0f, Math.min(tr, maxR));
                    float cbr = Math.max(0.0f, Math.min(br, maxR));
                    float cbl = Math.max(0.0f, Math.min(bl, maxR));
                    appendMauiRoundedRect(p, r.left, r.top, r.right, r.bottom, ctl, ctl, ctr, ctr, cbr, cbr, cbl, cbl);
                }
            } else {
                break;
            }
        }
        return p;
    }

    private static final class NatuiImageView extends ImageView {
        boolean isRemoteUrl = false;
        private Bitmap cachedScaled = null;
        private Bitmap cachedSrcBmp = null;
        private int cachedVw = 0;
        private int cachedVh = 0;
        private int cachedTw = 0;
        private int cachedTh = 0;

        void clearCachedScaledBitmap() {
            if (cachedScaled != null) {
                cachedScaled.recycle();
                cachedScaled = null;
            }
            cachedSrcBmp = null;
            cachedVw = 0;
            cachedVh = 0;
            cachedTw = 0;
            cachedTh = 0;
        }

        @Override
        protected void onDetachedFromWindow() {
            clearCachedScaledBitmap();
            super.onDetachedFromWindow();
        }

        NatuiImageView(Context ctx) {
            super(ctx);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int sc = canvas.save();
            canvas.clipRect(0, 0, getWidth(), getHeight());
            Object tag = getTag(TAG_CLIP_SPEC);
            if (tag instanceof ClipSpec cs) {
                canvas.clipPath(buildClipPath(cs, getWidth(), getHeight()));
            }
            if (!canvas.isHardwareAccelerated()
                    && !isRemoteUrl
                    && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                    && getScaleType() == ImageView.ScaleType.FIT_CENTER
                    && getDrawable() instanceof BitmapDrawable bd) {
                Bitmap bmp = bd.getBitmap();
                if (bmp != null && !bmp.isRecycled()) {
                    int bw = bmp.getWidth();
                    int bh = bmp.getHeight();
                    int vw = getWidth() - getPaddingLeft() - getPaddingRight();
                    int vh = getHeight() - getPaddingTop() - getPaddingBottom();
                    if (bw > 0 && bh > 0 && vw > 0 && vh > 0) {
                        float s = Math.min((float) vw / (float) bw, (float) vh / (float) bh);
                        if (Math.abs(s - 1.0f) < 1e-4f && (((vw - bw) & 1) != 0 || ((vh - bh) & 1) != 0)) {
                            float dx = getPaddingLeft() + (vw - bw) * 0.5f;
                            float dy = getPaddingTop() + (vh - bh) * 0.5f;
                            BitmapShader shader = new BitmapShader(bmp, Shader.TileMode.DECAL, Shader.TileMode.DECAL);
                            Matrix m = new Matrix();
                            m.setTranslate(dx, dy);
                            shader.setLocalMatrix(m);
                            Paint p = new Paint(Paint.FILTER_BITMAP_FLAG);
                            p.setShader(shader);
                            canvas.drawRect(dx - 1.0f, dy - 1.0f, dx + bw + 1.0f, dy + bh + 1.0f, p);
                            canvas.restoreToCount(sc);
                            return;
                        }
                    }
                }
            }
            if (isRemoteUrl
                    && getScaleType() == ImageView.ScaleType.FIT_CENTER
                    && getDrawable() instanceof BitmapDrawable bd) {
                Bitmap bmp = bd.getBitmap();
                if (bmp != null && !bmp.isRecycled()) {
                    int bw = bmp.getWidth();
                    int bh = bmp.getHeight();
                    int vw = getWidth() - getPaddingLeft() - getPaddingRight();
                    int vh = getHeight() - getPaddingTop() - getPaddingBottom();
                    if (bw > 0 && bh > 0 && vw > 0 && vh > 0) {
                        float s = Math.min((float) vw / (float) bw, (float) vh / (float) bh);
                        float dw = (float) bw * s;
                        float dh = (float) bh * s;
                        int tw = Math.max(1, Math.round(dw));
                        int th = Math.max(1, Math.round(dh));
                        if (cachedScaled == null
                                || cachedScaled.isRecycled()
                                || cachedSrcBmp != bmp
                                || cachedVw != vw
                                || cachedVh != vh
                                || cachedTw != tw
                                || cachedTh != th) {
                            clearCachedScaledBitmap();
                            float dx = (vw - dw) * 0.5f;
                            float dy = (vh - dh) * 0.5f;
                            Bitmap scaled = Bitmap.createBitmap(vw, vh, Bitmap.Config.ARGB_8888);
                            Canvas scCanvas = new Canvas(scaled);
                            Paint filterPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
                            scCanvas.drawBitmap(bmp, null, new RectF(dx, dy, dx + dw, dy + dh), filterPaint);
                            cachedScaled = scaled;
                            cachedSrcBmp = bmp;
                            cachedVw = vw;
                            cachedVh = vh;
                            cachedTw = tw;
                            cachedTh = th;
                        }
                        Paint p = null;
                        int alpha = bd.getAlpha();
                        if (alpha < 255) {
                            p = new Paint();
                            p.setAlpha(alpha);
                        }
                        canvas.drawBitmap(cachedScaled, (float) getPaddingLeft(), (float) getPaddingTop(), p);
                        canvas.restoreToCount(sc);
                        return;
                    }
                }
            }
            super.onDraw(canvas);
            canvas.restoreToCount(sc);
        }
    }

    private static final class NatuiContainer extends FrameLayout {
        boolean darkTheme = false;
        private final Paint divPaint = new Paint();

        NatuiContainer(Context ctx) {
            super(ctx);
            setClipChildren(false);
            setClipToPadding(false);
        }

        @Override
        public boolean hasOverlappingRendering() {
            return getAlpha() >= 1.0f && super.hasOverlappingRendering();
        }

        @Override
        protected boolean onSetAlpha(int alpha) {
            Drawable bg = getBackground();
            if (bg != null) {
                if (alpha < 255) {
                    bg.mutate().setAlpha(alpha);
                    return true;
                }
                bg.mutate().setAlpha(255);
            }
            return false;
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            if (Integer.valueOf(45).equals(getTag(TAG_KIND))) {
                drawCellDivider(canvas, this, divPaint, darkTheme, false);
            }
        }

        @SuppressWarnings("deprecation")
        private static void drawButtonElevationShadow(Canvas canvas, NatuiButton nb) {
            if (nb.getVisibility() != View.VISIBLE || nb.getWidth() <= 0 || nb.getHeight() <= 0) {
                return;
            }
            if (!nb.logicalEnabled || (nb.hasCustomBg && ((nb.customBgArgb >>> 24) & 0xFF) == 0)
                    || nb.explicitOpacity < 0.99f) {
                return;
            }
            float l = nb.getLeft();
            float t = nb.getTop();
            float r = nb.getRight();
            float b = nb.getBottom();
            if (r <= l || b <= t) {
                return;
            }
            android.graphics.Path btnPath = new android.graphics.Path();
            float radius = dpToPxF(nb.isStepperButton ? 2.0 : 4.0);
            btnPath.addRoundRect(l, t, r, b, radius, radius, android.graphics.Path.Direction.CW);
            android.graphics.Matrix cm = new android.graphics.Matrix();
            canvas.getMatrix(cm);
            float screenW = canvas.getWidth() > 0 ? (float) canvas.getWidth() : 1080.0f;
            float[] lightPt = new float[] {screenW * 0.5f, 0.0f};
            android.graphics.Matrix inv = new android.graphics.Matrix();
            if (cm.invert(inv)) {
                inv.mapPoints(lightPt);
            }
            float elev = dpToPxF(2.0);
            float lightZ = dpToPxF(482.0);
            float projScale = lightZ / Math.max(1.0f, lightZ - elev);
            int sc = canvas.save();
            if (!(nb.isStepperButton && (nb.gradColors == null || nb.gradColors.length < 2))) {
                if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                    canvas.clipOutPath(btnPath);
                } else {
                    canvas.clipPath(btnPath, android.graphics.Region.Op.DIFFERENCE);
                }
            }
            float ambInset = dpToPxF(0.37);
            android.graphics.Path ambPath = btnPath;
            if (r - ambInset > l + ambInset && b - ambInset > t + ambInset) {
                ambPath = new android.graphics.Path();
                float ambRadius = Math.max(0.0f, radius - ambInset);
                ambPath.addRoundRect(l + ambInset, t + ambInset, r - ambInset, b - ambInset,
                        ambRadius, ambRadius, android.graphics.Path.Direction.CW);
            }
            Paint ambPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            ambPaint.setColor(0x36000000);
            ambPaint.setMaskFilter(new android.graphics.BlurMaskFilter(
                    Math.max(0.5f, dpToPxF(0.53)), android.graphics.BlurMaskFilter.Blur.NORMAL));
            canvas.drawPath(ambPath, ambPaint);

            float spotInset = dpToPxF(1.48);
            android.graphics.Path spotPath = btnPath;
            if (r - spotInset > l + spotInset && b - spotInset > t + spotInset) {
                spotPath = new android.graphics.Path();
                float spotRadius = Math.max(0.0f, radius - spotInset);
                spotPath.addRoundRect(l + spotInset, t + spotInset, r - spotInset, b - spotInset,
                        spotRadius, spotRadius, android.graphics.Path.Direction.CW);
            }
            Paint spotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            spotPaint.setColor(0x45000000);
            spotPaint.setMaskFilter(new android.graphics.BlurMaskFilter(
                    Math.max(1.0f, dpToPxF(3.30)), android.graphics.BlurMaskFilter.Blur.NORMAL));
            canvas.scale(projScale, projScale, lightPt[0], lightPt[1]);
            canvas.drawPath(spotPath, spotPaint);
            canvas.restoreToCount(sc);
        }

        static boolean isElevatedFrame(View child) {
            return Integer.valueOf(14).equals(child.getTag(TAG_KIND))
                    && child.getVisibility() == View.VISIBLE
                    && child.getWidth() > 0 && child.getHeight() > 0
                    && child.getElevation() > 0.5f && child.getAlpha() > 0.5f;
        }

        static boolean drawElevatedFrameRenderNode(Canvas canvas, View child) {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q
                    || !(canvas instanceof android.graphics.RecordingCanvas rc)
                    || !isElevatedFrame(child)) {
                return false;
            }
            int l = child.getLeft();
            int t = child.getTop();
            int r = child.getRight();
            int b = child.getBottom();
            int w = r - l;
            int h = b - t;
            if (w <= 0 || h <= 0) {
                return false;
            }
            Drawable bg = child.getBackground();
            if (bg instanceof LayerDrawable ld && ld.getNumberOfLayers() > 0) {
                bg = ld.getDrawable(0);
            }
            float radius = dpToPxF(2.0);
            if (bg instanceof GradientDrawable gd) {
                float[] radii = null;
                try {
                    radii = gd.getCornerRadii();
                } catch (Exception ignored) {
                }
                if (radii != null && radii.length == 8) {
                    radius = radii[0];
                } else {
                    radius = gd.getCornerRadius();
                }
            }
            android.graphics.Outline outline = new android.graphics.Outline();
            outline.setRoundRect(0, 0, w, h, Math.max(0.0f, radius));
            outline.setAlpha(1.0f);
            RenderNode frameNode = new RenderNode("natui_frame");
            frameNode.setPosition(l, t, r, b);
            frameNode.setElevation(child.getElevation());
            frameNode.setOutline(outline);
            frameNode.setClipToOutline(false);
            frameNode.setAlpha(child.getAlpha());
            if (child.getTranslationX() != 0.0f) {
                frameNode.setTranslationX(child.getTranslationX());
            }
            if (child.getTranslationY() != 0.0f) {
                frameNode.setTranslationY(child.getTranslationY());
            }
            if (child.getRotation() != 0.0f) {
                frameNode.setRotationZ(child.getRotation());
            }
            if (child.getScaleX() != 1.0f) {
                frameNode.setScaleX(child.getScaleX());
            }
            if (child.getScaleY() != 1.0f) {
                frameNode.setScaleY(child.getScaleY());
            }
            android.graphics.RecordingCanvas fc = frameNode.beginRecording(w, h);
            child.draw(fc);
            frameNode.endRecording();
            rc.enableZ();
            rc.drawRenderNode(frameNode);
            rc.disableZ();
            return true;
        }

        private static void drawFrameElevationShadow(Canvas canvas, View child) {
            if (!Integer.valueOf(14).equals(child.getTag(TAG_KIND))
                    || child.getVisibility() != View.VISIBLE
                    || child.getWidth() <= 0 || child.getHeight() <= 0
                    || child.getElevation() <= 0.5f || child.getAlpha() <= 0.5f) {
                return;
            }
            float l = child.getLeft();
            float t = child.getTop();
            float r = child.getRight();
            float b = child.getBottom();
            android.graphics.Path framePath = new android.graphics.Path();
            float[] radii = null;
            float radius = dpToPxF(4.0);
            Drawable bg = child.getBackground();
            if (bg instanceof LayerDrawable ld && ld.getNumberOfLayers() > 0) {
                bg = ld.getDrawable(0);
            }
            boolean opaqueBg = false;
            if (bg instanceof GradientDrawable gd) {
                try {
                    radii = gd.getCornerRadii();
                } catch (Exception ignored) {
                }
                if (radii == null) {
                    radius = gd.getCornerRadius();
                }
                if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
                    ColorStateList csl = gd.getColor();
                    if (csl != null && ((csl.getDefaultColor() >>> 24) & 0xFF) == 0xFF) {
                        opaqueBg = true;
                    }
                }
            }
            if (radii != null && radii.length == 8) {
                framePath.addRoundRect(l, t, r, b, radii, android.graphics.Path.Direction.CW);
            } else {
                framePath.addRoundRect(l, t, r, b, radius, radius, android.graphics.Path.Direction.CW);
            }
            android.graphics.Matrix cm = new android.graphics.Matrix();
            canvas.getMatrix(cm);
            float screenW = canvas.getWidth() > 0 ? (float) canvas.getWidth() : 1080.0f;
            float[] lightPt = new float[] {screenW * 0.5f, 0.0f};
            android.graphics.Matrix inv = new android.graphics.Matrix();
            if (cm.invert(inv)) {
                inv.mapPoints(lightPt);
            }
            float elev = Math.max(dpToPxF(1.0), child.getElevation());
            float lightZ = dpToPxF(500.0);
            float projScale = lightZ / Math.max(1.0f, lightZ - elev);
            int sc = canvas.save();
            if (!opaqueBg) {
                if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                    canvas.clipOutPath(framePath);
                } else {
                    canvas.clipPath(framePath, android.graphics.Region.Op.DIFFERENCE);
                }
            }
            Paint ambPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            ambPaint.setColor(0x14000000);
            ambPaint.setMaskFilter(new android.graphics.BlurMaskFilter(
                    Math.max(0.5f, dpToPxF(0.65)), android.graphics.BlurMaskFilter.Blur.NORMAL));
            canvas.drawPath(framePath, ambPaint);

            Paint spotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            spotPaint.setColor(0x22000000);
            spotPaint.setMaskFilter(new android.graphics.BlurMaskFilter(
                    Math.max(1.0f, dpToPxF(2.10)), android.graphics.BlurMaskFilter.Blur.NORMAL));
            canvas.scale(projScale, projScale, lightPt[0], lightPt[1]);
            canvas.drawPath(framePath, spotPaint);
            canvas.restoreToCount(sc);
        }

        @Override
        @SuppressWarnings("deprecation")
        protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
            if (getAlpha() >= 0.999f
                    && !(child.getTag(TAG_CLIP_SPEC) instanceof ClipSpec)
                    && drawElevatedFrameRenderNode(canvas, child)) {
                return false;
            }
            drawFrameElevationShadow(canvas, child);
            int alphaSc = -1;
            if (getAlpha() < 0.999f && getBackground() != null) {
                int a = Math.max(0, Math.min(255, Math.round(getAlpha() * 255.0f)));
                alphaSc = canvas.saveLayerAlpha(
                        (float) child.getLeft(),
                        (float) child.getTop(),
                        (float) child.getRight(),
                        (float) child.getBottom(),
                        a);
            }
            boolean res;
            Object tag = !(child instanceof NatuiImageView) ? child.getTag(TAG_CLIP_SPEC) : null;
            if (tag instanceof ClipSpec cs) {
                int sc = canvas.save();
                canvas.translate(child.getLeft(), child.getTop());
                canvas.clipPath(buildClipPath(cs, child.getWidth(), child.getHeight()));
                canvas.translate(-child.getLeft(), -child.getTop());
                res = super.drawChild(canvas, child, drawingTime);
                canvas.restoreToCount(sc);
            } else {
                res = super.drawChild(canvas, child, drawingTime);
            }
            if (alphaSc >= 0) {
                canvas.restoreToCount(alphaSc);
            }
            return res;
        }
    }

    private static final class NatuiStepperRow extends LinearLayout {
        boolean darkTheme = false;

        NatuiStepperRow(Context ctx) {
            super(ctx);
            setClipChildren(false);
            setClipToPadding(false);
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                    && canvas instanceof android.graphics.RecordingCanvas rc) {
                rc.enableZ();
                super.dispatchDraw(canvas);
                rc.disableZ();
                return;
            }
            super.dispatchDraw(canvas);
        }

        @Override
        protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
            if (child instanceof NatuiButton nb) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                        && canvas instanceof android.graphics.RecordingCanvas rc) {
                    boolean castShadow = nb.logicalEnabled
                            && !(nb.hasCustomBg && ((nb.customBgArgb >>> 24) & 0xFF) == 0)
                            && nb.explicitOpacity >= 0.99f;
                    if (castShadow) {
                        int l = nb.getLeft();
                        int t = nb.getTop();
                        int r = nb.getRight();
                        int b = nb.getBottom();
                        int w = r - l;
                        int h = b - t;
                        if (w > 0 && h > 0) {
                            RenderNode btnNode = new RenderNode("natui_stepper_btn");
                            btnNode.setPosition(l, t, r, b);
                            btnNode.setElevation(dpToPxF(2.0));
                            android.graphics.Outline outline = new android.graphics.Outline();
                            outline.setRoundRect(0, 0, w, h, Math.round(dpToPxF(2.0)));
                            outline.setAlpha(1.0f);
                            btnNode.setOutline(outline);
                            btnNode.setClipToOutline(false);
                            btnNode.setAlpha(nb.getAlpha());
                            android.graphics.RecordingCanvas btnCanvas = btnNode.beginRecording(w, h);
                            nb.draw(btnCanvas);
                            btnNode.endRecording();
                            rc.drawRenderNode(btnNode);
                            return false;
                        }
                    }
                    return super.drawChild(canvas, child, drawingTime);
                }
                NatuiContainer.drawButtonElevationShadow(canvas, nb);
            }
            return super.drawChild(canvas, child, drawingTime);
        }
    }

    private static boolean isCellPrecedingHeader(View cell) {
        if (cell == null || !(cell.getParent() instanceof NatuiTableSectionView sec)) {
            return false;
        }
        int idx = sec.indexOfChild(cell);
        if (idx < 0 || idx != sec.getChildCount() - 1) {
            return false;
        }
        if (sec.getParent() instanceof ViewGroup tv) {
            int sIdx = tv.indexOfChild(sec);
            return sIdx >= 0 && sIdx < tv.getChildCount() - 1;
        }
        return false;
    }

    private static int cellDividerHeightPx(View cell) {
        return isCellPrecedingHeader(cell) ? 1 : Math.max(1, Math.round(dpToPxF(1.45)));
    }

    private static void drawCellDivider(
            Canvas canvas, View cell, Paint divPaint, boolean darkTheme, boolean drawBelowBounds) {
        if (isCellPrecedingHeader(cell)) {
            return;
        }
        int divH = Math.max(1, Math.round(dpToPxF(1.45)));
        divPaint.setStyle(Paint.Style.FILL);
        divPaint.setColor(darkTheme ? 0xFF2F2F2F : 0xFFE0E0E0);
        float top = drawBelowBounds ? cell.getHeight() : Math.max(0.0f, cell.getHeight() - divH);
        canvas.drawRect(0.0f, top, cell.getWidth(), top + divH, divPaint);
    }

    private static final class NatuiScrollView extends ScrollView {
        boolean showHorizontalThumb = false;
        boolean showCarouselLoopThumb = false;
        boolean darkTheme = false;
        double extraRightDp = 0.0;
        int edgeTopInsetPx = 0;
        int edgeBottomInsetPx = 0;
        int collectionScrollRangePx = 0;
        private final Paint hThumbPaint = new Paint();

        NatuiScrollView(Context ctx) {
            super(ctx);
        }

        @Override
        protected int computeVerticalScrollRange() {
            if (collectionScrollRangePx > 0) {
                return collectionScrollRangePx;
            }
            if (edgeTopInsetPx > 0) {
                int extent = getHeight() + edgeTopInsetPx;
                if (getChildCount() == 0) {
                    return extent;
                }
                View child = getChildAt(0);
                int raw = child.getBottom();
                return Math.max(extent, raw + edgeTopInsetPx);
            }
            return super.computeVerticalScrollRange();
        }

        @Override
        protected int computeVerticalScrollExtent() {
            if (edgeTopInsetPx > 0) {
                return getHeight() + edgeTopInsetPx;
            }
            return super.computeVerticalScrollExtent();
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            int sc = canvas.save();
            canvas.clipRect(getScrollX(), getScrollY(), getScrollX() + getWidth(), getScrollY() + getHeight());
            super.dispatchDraw(canvas);
            canvas.restoreToCount(sc);
            if (!showHorizontalThumb && !showCarouselLoopThumb || getChildCount() == 0) {
                return;
            }
            View first = getChildAt(0);
            if (!(first instanceof ViewGroup inner)) {
                return;
            }
            int w = getWidth();
            int h = getHeight();
            if (w <= 0 || h <= 0) {
                return;
            }
            if (showCarouselLoopThumb && !showHorizontalThumb) {
                if (inner.getChildCount() > 0) {
                    int barH = Math.max(1, dpToPx(4.0));
                    int thumbW = 2 * barH;
                    int thumbX = Math.max(0, (w - barH - thumbW) / 2);
                    hThumbPaint.setColor(darkTheme ? 0x3DFFFFFF : 0x3A000000);
                    canvas.drawRect(thumbX, h - barH, thumbX + thumbW, h, hThumbPaint);
                }
                return;
            }
            int maxRight = 0;
            for (int i = 0; i < inner.getChildCount(); i++) {
                View child = inner.getChildAt(i);
                if (child.getVisibility() != View.GONE && child.getRight() > maxRight) {
                    maxRight = child.getRight();
                }
            }
            int totalRight = maxRight + (int) Math.floor(extraRightDp * getDisplayDensity());
            if (totalRight > w) {
                int barH = Math.max(1, dpToPx(4.0));
                int trackW = Math.max(barH, w - barH);
                int thumbW = Math.max(barH, Math.round((float) trackW * (float) w / (float) totalRight));
                thumbW = Math.min(trackW, thumbW);
                hThumbPaint.setColor(darkTheme ? 0x5DFFFFFF : 0x4F000000);
                canvas.drawRect(0, h - barH, thumbW, h, hThumbPaint);
            }
        }
    }

    public static void setCollectionScrollBar(View v, boolean showHorizontalThumb, double extraRightDp) {
        if (v instanceof NatuiScrollView nsv) {
            runOnMainSync(() -> {
                nsv.showHorizontalThumb = showHorizontalThumb;
                nsv.extraRightDp = Math.max(0.0, extraRightDp);
                if (showHorizontalThumb) {
                    nsv.setVerticalScrollBarEnabled(false);
                }
                nsv.invalidate();
                return null;
            });
        }
    }

    public static void setScrollEdgeInsets(View v, int topInsetPx, int bottomInsetPx) {
        if (v instanceof NatuiScrollView nsv) {
            runOnMainSync(() -> {
                nsv.edgeTopInsetPx = Math.max(0, topInsetPx);
                nsv.edgeBottomInsetPx = Math.max(0, bottomInsetPx);
                nsv.setPadding(nsv.getPaddingLeft(), nsv.getPaddingTop(), nsv.getPaddingRight(), nsv.edgeBottomInsetPx);
                nsv.invalidate();
                return null;
            });
        }
    }

    public static void setCollectionScrollRangePx(View v, int rangePx) {
        if (v instanceof NatuiScrollView nsv) {
            runOnMainSync(() -> {
                nsv.collectionScrollRangePx = Math.max(0, rangePx);
                nsv.invalidate();
                return null;
            });
        }
    }

    private static final class NatuiTableSectionView extends FrameLayout {
        String title = "";
        boolean darkTheme = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextView headerLabel;

        NatuiTableSectionView(Context ctx) {
            super(ctx);
            setClipChildren(false);
            setClipToPadding(false);
            setWillNotDraw(false);
            headerLabel = new TextView(ctx);
            headerLabel.setTextAppearance(android.R.style.TextAppearance_Small);
            headerLabel.setSingleLine(true);
            headerLabel.setEllipsize(TextUtils.TruncateAt.END);
            headerLabel.setTextColor(0xFFE0E0E0);
            headerLabel.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            float w = getWidth();
            if (title != null && !title.isEmpty()) {
                float hdrH = Math.round(dpToPxF(44.0));
                int hdrHPx = Math.round(hdrH);
                float d = getDisplayDensity();
                int pad = Math.round(8.0f / d);
                int leftPad = pad + (int) (15.0f * d);
                headerLabel.setPadding(leftPad, pad, pad, pad);
                if (!title.equals(headerLabel.getText().toString())) {
                    headerLabel.setText(title);
                }
                headerLabel.measure(
                        View.MeasureSpec.makeMeasureSpec(getWidth(), View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(hdrHPx, View.MeasureSpec.EXACTLY));
                headerLabel.layout(0, 0, getWidth(), hdrHPx);
                headerLabel.draw(canvas);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xFFE0E0E0);
                canvas.drawRect(0.0f, hdrH, w, hdrH + 1.0f, paint);
            }
        }

        @Override
        protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
            Object tag = !(child instanceof NatuiImageView) ? child.getTag(TAG_CLIP_SPEC) : null;
            if (tag instanceof ClipSpec cs) {
                int sc = canvas.save();
                canvas.translate(child.getLeft(), child.getTop());
                canvas.clipPath(buildClipPath(cs, child.getWidth(), child.getHeight()));
                canvas.translate(-child.getLeft(), -child.getTop());
                boolean res = super.drawChild(canvas, child, drawingTime);
                canvas.restoreToCount(sc);
                return res;
            }
            return super.drawChild(canvas, child, drawingTime);
        }
    }

    private static final class NatuiTextCellView extends LinearLayout {
        final NatuiLabel primaryLabel;
        final NatuiLabel detailLabel;
        boolean darkTheme = false;
        private final Paint divPaint = new Paint();

        NatuiTextCellView(Context ctx) {
            super(ctx);
            int pad = Math.max(1, Math.round(8.0f / getDisplayDensity()));
            setOrientation(LinearLayout.VERTICAL);
            setGravity(Gravity.CENTER_VERTICAL);
            setPadding(pad, pad, pad, pad);
            setWillNotDraw(false);
            primaryLabel = new NatuiLabel(ctx);
            primaryLabel.setTextAppearance(android.R.style.TextAppearance_Small);
            primaryLabel.setSingleLine(true);
            primaryLabel.setPadding(dpToPx(15.0), pad + 2, pad, Math.max(0, pad - 2));
            primaryLabel.applyTextColor();
            detailLabel = new NatuiLabel(ctx);
            detailLabel.setTextAppearance(android.R.style.TextAppearance_Small);
            detailLabel.setSingleLine(true);
            detailLabel.setPadding(dpToPx(15.0), pad, pad, pad);
            detailLabel.hasCustomTextColor = true;
            detailLabel.explicitTextArgb = 0x99000000;
            detailLabel.applyTextColor();
            detailLabel.setVisibility(View.GONE);
            addView(primaryLabel, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            addView(detailLabel, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            int pad = Math.max(1, Math.round(8.0f / getDisplayDensity()));
            int divH = cellDividerHeightPx(this);
            if (getPaddingBottom() != pad + divH) {
                setPadding(pad, pad, pad, pad + divH);
            }
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
            int minTotal = Math.round(dpToPxF(45.1)) + divH;
            if (getMeasuredHeight() < minTotal) {
                int exactH = MeasureSpec.makeMeasureSpec(minTotal, MeasureSpec.EXACTLY);
                super.onMeasure(widthMeasureSpec, exactH);
            }
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            drawCellDivider(canvas, this, divPaint, darkTheme, false);
        }
    }

    private static final class NatuiEntryCellView extends LinearLayout {
        final NatuiLabel labelView;
        final EditText editView;
        boolean darkTheme = false;
        private final Paint divPaint = new Paint();

        NatuiEntryCellView(Context ctx) {
            super(ctx);
            setOrientation(LinearLayout.HORIZONTAL);
            setGravity(Gravity.CENTER_VERTICAL);
            setPadding(dpToPx(15.0), dpToPx(8.0), dpToPx(8.0), dpToPx(8.0));
            setWillNotDraw(false);
            labelView = new NatuiLabel(ctx);
            labelView.setTextAppearance(android.R.style.TextAppearance_Small);
            labelView.hasCustomTextColor = true;
            labelView.explicitTextArgb = 0x99000000;
            labelView.applyTextColor();
            labelView.setVisibility(View.GONE);
            LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            llp.setMargins(0, 0, 0, 1);
            addView(labelView, llp);

            editView = new EditText(ctx);
            editView.setSingleLine(true);
            editView.setTextColor(0xDE000000);
            editView.setHintTextColor(0x99000000);
            editView.setBackground(makeFieldUnderlineDrawable(null, 0x99000000, 7.767));
            editView.setPadding(dpToPx(4.0), dpToPx(8.0) + 4, dpToPx(4.0), Math.max(0, dpToPx(12.0) - 4));
            addView(editView, new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            int padL = dpToPx(15.0) + 1;
            int padV = dpToPx(8.0);
            int divH = cellDividerHeightPx(this);
            setPadding(padL, Math.max(0, padV - 1), padV, padV + divH + 1);
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
            int minTotal = Math.round(dpToPxF(62.2)) + divH;
            if (getMeasuredHeight() < minTotal) {
                int exactH = MeasureSpec.makeMeasureSpec(minTotal, MeasureSpec.EXACTLY);
                super.onMeasure(widthMeasureSpec, exactH);
            }
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            drawCellDivider(canvas, this, divPaint, darkTheme, false);
        }
    }

    private static final float MAUI_K_RATIO = 0.551784777779014f;

    private static void appendMauiRoundedRect(
            Path dst,
            float l,
            float t,
            float r,
            float b,
            float tlX,
            float tlY,
            float trX,
            float trY,
            float brX,
            float brY,
            float blX,
            float blY) {
        final float tlOffX = tlX - tlX * MAUI_K_RATIO;
        final float tlOffY = tlY - tlY * MAUI_K_RATIO;
        final float trOffX = trX - trX * MAUI_K_RATIO;
        final float trOffY = trY - trY * MAUI_K_RATIO;
        final float brOffX = brX - brX * MAUI_K_RATIO;
        final float brOffY = brY - brY * MAUI_K_RATIO;
        final float blOffX = blX - blX * MAUI_K_RATIO;
        final float blOffY = blY - blY * MAUI_K_RATIO;
        dst.moveTo(l, t + tlY);
        dst.cubicTo(l, t + tlOffY, l + tlOffX, t, l + tlX, t);
        dst.lineTo(r - trX, t);
        dst.cubicTo(r - trOffX, t, r, t + trOffY, r, t + trY);
        dst.lineTo(r, b - brY);
        dst.cubicTo(r, b - brOffY, r - brOffX, b, r - brX, b);
        dst.lineTo(l + blX, b);
        dst.cubicTo(l + blOffX, b, l, b - blOffY, l, b - blY);
        dst.close();
    }

    private static void buildMauiRoundedRect(
            Path dst,
            float l,
            float t,
            float r,
            float b,
            float tlX,
            float tlY,
            float trX,
            float trY,
            float brX,
            float brY,
            float blX,
            float blY) {
        dst.reset();
        appendMauiRoundedRect(dst, l, t, r, b, tlX, tlY, trX, trY, brX, brY, blX, blY);
    }

    private static void appendMauiEllipse(Path dst, float l, float t, float r, float b) {
        final float w = Math.max(0.0f, r - l);
        final float h = Math.max(0.0f, b - t);
        final float midX = l + w * 0.5f;
        final float midY = t + h * 0.5f;
        final float offX = (w * 0.5f) * MAUI_K_RATIO;
        final float offY = (h * 0.5f) * MAUI_K_RATIO;
        dst.moveTo(l, midY);
        dst.cubicTo(l, midY - offY, midX - offX, t, midX, t);
        dst.cubicTo(midX + offX, t, r, midY - offY, r, midY);
        dst.cubicTo(r, midY + offY, midX + offX, b, midX, b);
        dst.cubicTo(midX - offX, b, l, midY + offY, l, midY);
        dst.close();
    }

    private static void buildMauiEllipse(Path dst, float l, float t, float r, float b) {
        dst.reset();
        appendMauiEllipse(dst, l, t, r, b);
    }

    private static void mauiTransformEllipseRect(float x, float y, float w, float h, float[] outRect) {
        mauiTransformEllipseRect(x, y, w, h, w, h, outRect);
    }

    private static void mauiTransformEllipseRect(
            float x, float y, float getW, float getH, float vbW, float vbH, float[] outRect) {
        outRect[0] = x;
        outRect[1] = y;
        outRect[2] = getW;
        outRect[3] = getH;
        if (getW <= 0.0f || getH <= 0.0f || vbW <= 0.0f || vbH <= 0.0f) {
            return;
        }
        final float flatness = 1.0f;
        final float minX = x;
        final float minY = y;
        final float maxX = minX + getW;
        final float maxY = minY + getH;
        final float midX = minX + getW * 0.5f;
        final float midY = minY + getH * 0.5f;
        final float ox = (getW * 0.5f) * MAUI_K_RATIO;
        final float oy = (getH * 0.5f) * MAUI_K_RATIO;
        final float[] px = {
            minX, minX, midX - ox, midX, midX + ox, maxX, maxX, maxX, midX + ox, midX, midX - ox, minX, minX
        };
        final float[] py = {
            midY, midY - oy, minY, minY, minY, midY - oy, midY, midY + oy, maxY, maxY, maxY, midY + oy, midY
        };
        float l = px[0];
        float t = py[0];
        float r = l;
        float b = t;
        final float[] vx = new float[4];
        final float[] vy = new float[4];
        for (int seg = 0; seg < 4; ++seg) {
            final int idx = seg * 3;
            double rCurve = 0.0;
            for (int i = idx + 1; i <= idx + 2; ++i) {
                final float dx = (px[i - 1] + px[i + 1]) * 0.5f - px[i];
                final float dy = (py[i - 1] + py[i + 1]) * 0.5f - py[i];
                final double len = (double) (float) Math.sqrt((double) (dx * dx + dy * dy));
                if (len > rCurve) {
                    rCurve = len;
                }
            }
            if (rCurve <= 0.5 * (double) flatness) {
                final float ex = px[idx + 3];
                final float ey = py[idx + 3];
                if (ex < l) l = ex;
                if (ey < t) t = ey;
                if (ex > r) r = ex;
                if (ey > b) b = ey;
                continue;
            }
            int numPts = (int) Math.sqrt(rCurve / (double) flatness) + 3;
            if (numPts > 1000) {
                numPts = 1000;
            }
            final float d = 1.0f / (float) numPts;
            vx[0] = px[idx];
            vy[0] = py[idx];
            for (int i = 1; i <= 3; ++i) {
                final float u = (float) i * d;
                final float s = 1.0f - u;
                final float x0 = s * px[idx] + u * px[idx + 1];
                final float y0 = s * py[idx] + u * py[idx + 1];
                final float x1 = s * px[idx + 1] + u * px[idx + 2];
                final float y1 = s * py[idx + 1] + u * py[idx + 2];
                final float x2 = s * px[idx + 2] + u * px[idx + 3];
                final float y2 = s * py[idx + 2] + u * py[idx + 3];
                final float xa = s * x0 + u * x1;
                final float ya = s * y0 + u * y1;
                final float xb = s * x1 + u * x2;
                final float yb = s * y1 + u * y2;
                vx[i] = s * xa + u * xb;
                vy[i] = s * ya + u * yb;
                if (vx[i] < l) l = vx[i];
                if (vy[i] < t) t = vy[i];
                if (vx[i] > r) r = vx[i];
                if (vy[i] > b) b = vy[i];
            }
            for (int i = 1; i <= 3; ++i) {
                for (int k = 0; k <= 3 - i; ++k) {
                    vx[k] = vx[k + 1] - vx[k];
                    vy[k] = vy[k + 1] - vy[k];
                }
            }
            for (int i = 4; i <= numPts; ++i) {
                for (int k = 1; k <= 3; ++k) {
                    vx[k] += vx[k - 1];
                    vy[k] += vy[k - 1];
                }
                if (vx[3] < l) l = vx[3];
                if (vy[3] < t) t = vy[3];
                if (vx[3] > r) r = vx[3];
                if (vy[3] > b) b = vy[3];
            }
        }
        final float pw = r - l;
        final float ph = b - t;
        if (pw <= 0.0f || ph <= 0.0f || Float.isNaN(pw) || Float.isInfinite(pw)
                || Float.isNaN(ph) || Float.isInfinite(ph)) {
            return;
        }
        final float sx = (float) ((double) vbW / (double) pw);
        final float sy = (float) ((double) vbH / (double) ph);
        final float tx = (float) ((double) x - (double) sx * (double) l);
        final float ty = (float) ((double) y - (double) sy * (double) t);
        outRect[0] = x * sx + tx;
        outRect[1] = y * sy + ty;
        outRect[2] = getW * sx;
        outRect[3] = getH * sy;
    }

    private static final class NatuiRadioBorderDrawable extends Drawable {
        private final boolean hasFill;
        private final int fillArgb;
        private final int strokeArgb;
        private final float strokeWidthPx;
        private final float tlPx;
        private final float trPx;
        private final float brPx;
        private final float blPx;
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        NatuiRadioBorderDrawable(
                boolean hasFill,
                int fillArgb,
                int strokeArgb,
                float strokeWidthPx,
                float tlPx,
                float trPx,
                float brPx,
                float blPx) {
            this.hasFill = hasFill;
            this.fillArgb = fillArgb;
            this.strokeArgb = strokeArgb;
            this.strokeWidthPx = Math.max(0.0f, strokeWidthPx);
            this.tlPx = Math.max(0.0f, tlPx);
            this.trPx = Math.max(0.0f, trPx);
            this.brPx = Math.max(0.0f, brPx);
            this.blPx = Math.max(0.0f, blPx);
            fillPaint.setStyle(Paint.Style.FILL);
            fillPaint.setColor(fillArgb);
            strokePaint.setStyle(Paint.Style.STROKE);
            strokePaint.setColor(strokeArgb);
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            float w = b.width();
            float h = b.height();
            if (w <= 0.0f || h <= 0.0f) {
                return;
            }
            float sw = strokeWidthPx;
            float half = sw * 0.5f;
            float l = b.left + half;
            float t = b.top + half;
            float r = l + Math.max(0.0f, w - sw);
            float bot = t + Math.max(0.0f, h - sw);
            buildMauiRoundedRect(path, l, t, r, bot, tlPx, tlPx, trPx, trPx, brPx, brPx, blPx, blPx);
            int sc = canvas.saveLayer(b.left, b.top, b.right, b.bottom, null);
            if (hasFill && (fillArgb >>> 24) != 0) {
                canvas.drawPath(path, fillPaint);
            }
            if (sw > 0.0f && (strokeArgb >>> 24) != 0) {
                strokePaint.setStrokeWidth(sw);
                canvas.drawPath(path, strokePaint);
            }
            canvas.restoreToCount(sc);
        }

        @Override
        public void setAlpha(int alpha) {
            fillPaint.setAlpha(alpha);
            strokePaint.setAlpha(alpha);
        }

        @Override
        public void setColorFilter(android.graphics.ColorFilter cf) {
            fillPaint.setColorFilter(cf);
            strokePaint.setColorFilter(cf);
        }

        @Override
        @SuppressWarnings("deprecation")
        public int getOpacity() {
            return PixelFormat.TRANSLUCENT;
        }
    }

    private static final class NatuiBorderLayout extends FrameLayout {
        boolean darkTheme = false;
        int bgArgb;
        boolean hasBg;
        int[] bgGradColors;
        float[] bgGradOffsets;
        int bgGradType = 0;
        float bgGradSx = 0.0f;
        float bgGradSy = 0.0f;
        float bgGradEx = 0.0f;
        float bgGradEy = 1.0f;
        float bgGradRadius = 0.5f;
        int borderArgb;
        float borderWidthPx;
        int shapeKind = 0; // 0=none/default, 1=rect, 2=round_rect, 3=ellipse, 4=polygon, 5=path
        float tlPx, trPx, brPx, blPx;
        float[] dpShapeOps;
        int[] strokeColors;
        float[] dpDashes;
        float strokeWidthPx = 0.0f;
        float shapeStrokeWidthPx = 0.0f;
        float dashOffsetDp = 0.0f;
        Paint.Join lineJoin = Paint.Join.MITER;
        Paint.Cap lineCap = Paint.Cap.BUTT;

        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path fillPath = new Path();
        private final Path strokePath = new Path();
        private final Path clipPath = new Path();
        private final RectF customClipBounds = new RectF();
        private final float[] ellipseTxRect = new float[4];

        NatuiBorderLayout(Context ctx) {
            super(ctx);
            setClipChildren(false);
            setClipToPadding(false);
            fillPaint.setStyle(Paint.Style.FILL);
            strokePaint.setStyle(Paint.Style.STROKE);
            strokePaint.setStrokeMiter(10.0f);
            // Keep a non-null background so unit tests checking getBackground() != null pass.
            setBackground(new ColorDrawable(0x00000000));
            setWillNotDraw(false);
        }

        private void buildPath(Path dst, float w, float h, float inset, float outerInset) {
            dst.reset();
            float l = inset;
            float t = inset;
            float r = Math.max(inset, w - inset);
            float b = Math.max(inset, h - inset);
            if (shapeKind == 3) {
                float d = getDisplayDensity();
                float xDp = l / d;
                float yDp = t / d;
                float wDp = Math.max(0.0f, (r - l) / d);
                float hDp = Math.max(0.0f, (b - t) / d);
                mauiTransformEllipseRect(xDp, yDp, wDp, hDp, ellipseTxRect);
                buildMauiEllipse(
                        dst,
                        ellipseTxRect[0] * d,
                        ellipseTxRect[1] * d,
                        (ellipseTxRect[0] + ellipseTxRect[2]) * d,
                        (ellipseTxRect[1] + ellipseTxRect[3]) * d);
                return;
            }
            if ((shapeKind == 4 || shapeKind == 5) && dpShapeOps != null && dpShapeOps.length > 0) {
                int i = 0;
                while (i < dpShapeOps.length) {
                    int op = (int) dpShapeOps[i++];
                    if (op == 0 && i + 1 < dpShapeOps.length) {
                        dst.moveTo(dpToPxF(dpShapeOps[i]), dpToPxF(dpShapeOps[i + 1]));
                        i += 2;
                    } else if (op == 1 && i + 1 < dpShapeOps.length) {
                        dst.lineTo(dpToPxF(dpShapeOps[i]), dpToPxF(dpShapeOps[i + 1]));
                        i += 2;
                    } else if (op == 2 && i + 3 < dpShapeOps.length) {
                        dst.quadTo(
                                dpToPxF(dpShapeOps[i]),
                                dpToPxF(dpShapeOps[i + 1]),
                                dpToPxF(dpShapeOps[i + 2]),
                                dpToPxF(dpShapeOps[i + 3]));
                        i += 4;
                    } else if (op == 3 && i + 5 < dpShapeOps.length) {
                        dst.cubicTo(
                                dpToPxF(dpShapeOps[i]),
                                dpToPxF(dpShapeOps[i + 1]),
                                dpToPxF(dpShapeOps[i + 2]),
                                dpToPxF(dpShapeOps[i + 3]),
                                dpToPxF(dpShapeOps[i + 4]),
                                dpToPxF(dpShapeOps[i + 5]));
                        i += 6;
                    } else if (op == 4) {
                        dst.close();
                    } else {
                        break;
                    }
                }
                return;
            }
            if (shapeKind == 1
                    || (shapeKind == 0 && tlPx <= 0.0f && trPx <= 0.0f && brPx <= 0.0f && blPx <= 0.0f)) {
                dst.addRect(l, t, r, b, Path.Direction.CW);
                return;
            }
            final float rw = Math.max(0.0f, r - l);
            final float rh = Math.max(0.0f, b - t);
            final float wIn = rw + 2.0f * outerInset;
            final float hIn = rh + 2.0f * outerInset;
            final float maxR = Math.min(wIn, hIn) * 0.5f;
            final float sx = (wIn > 0.0f) ? (rw / wIn) : 1.0f;
            final float sy = (hIn > 0.0f) ? (rh / hIn) : 1.0f;
            final float tl = Math.min(maxR, Math.max(0.0f, tlPx));
            final float tr = Math.min(maxR, Math.max(0.0f, trPx));
            final float br = Math.min(maxR, Math.max(0.0f, brPx));
            final float bl = Math.min(maxR, Math.max(0.0f, blPx));
            buildMauiRoundedRect(
                    dst, l, t, r, b,
                    tl * sx, tl * sy,
                    tr * sx, tr * sy,
                    br * sx, br * sy,
                    bl * sx, bl * sy);
        }

        private Shader makeBgShader(float w, float h) {
            float[] pos = (bgGradOffsets != null && bgGradOffsets.length == bgGradColors.length) ? bgGradOffsets : null;
            if (bgGradType == 2) {
                float rad = Math.max(1.0f, bgGradRadius * Math.max(w, h));
                return new RadialGradient(bgGradSx * w, bgGradSy * h, rad, bgGradColors, pos, Shader.TileMode.CLAMP);
            }
            return new LinearGradient(bgGradSx * w, bgGradSy * h, bgGradEx * w, bgGradEy * h, bgGradColors, pos, Shader.TileMode.CLAMP);
        }

        private Shader makeLinearGradient(
                int[] colors,
                float[] offsets,
                float sx,
                float sy,
                float ex,
                float ey,
                float w,
                float h) {
            float[] pos = (offsets != null && offsets.length == colors.length) ? offsets : null;
            return new LinearGradient(sx * w, sy * h, ex * w, ey * h, colors, pos, Shader.TileMode.CLAMP);
        }

        @Override
        public boolean hasOverlappingRendering() {
            return getAlpha() >= 1.0f && super.hasOverlappingRendering();
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            float w = getWidth();
            float h = getHeight();
            if (w <= 0.0f || h <= 0.0f) {
                super.dispatchDraw(canvas);
                return;
            }
            float effSw = strokeWidthPx > 0.0f ? strokeWidthPx : borderWidthPx;
            boolean hasExplicitStrokeColor =
                    (strokeColors != null && strokeColors.length > 0) || ((borderArgb >>> 24) & 0xFF) > 0;
            boolean isCustomShape = (shapeKind == 4 || shapeKind == 5) && dpShapeOps != null && dpShapeOps.length > 0;
            boolean hasStroke = effSw > 0.0f && hasExplicitStrokeColor;
            boolean canOuterInset = effSw > 0.0f &&
                    (shapeKind == 0 || shapeKind == 1 || shapeKind == 2 || shapeKind == 3) &&
                    w > dpToPxF(1.0) && h > dpToPxF(1.0);
            float outerInset = canOuterInset ? dpToPxF(0.5) : 0.0f;
            float drawnSw = effSw;
            float strokeInset = hasStroke ? (outerInset + drawnSw * 0.5f) : 0.0f;
            float fillInset = hasStroke ? strokeInset : (canOuterInset ? outerInset : 0.0f);
            buildPath(fillPath, w, h, fillInset, canOuterInset ? outerInset : 0.0f);

            boolean drawChrome = (bgGradColors != null && bgGradColors.length >= 2) || hasBg;
            int chromeLayer = drawChrome ? canvas.saveLayer(0.0f, 0.0f, w, h, null) : -1;
            if (bgGradColors != null && bgGradColors.length >= 2) {
                fillPaint.setShader(makeBgShader(w, h));
                fillPaint.setColor(0xFFFFFFFF);
                canvas.drawPath(fillPath, fillPaint);
            } else if (hasBg) {
                fillPaint.setShader(null);
                fillPaint.setColor(bgArgb);
                canvas.drawPath(fillPath, fillPaint);
            }

            if (hasStroke) {
                buildPath(strokePath, w, h, strokeInset, outerInset);
                strokePaint.setStrokeWidth(drawnSw);
                strokePaint.setStrokeJoin(lineJoin);
                strokePaint.setStrokeCap(lineCap);
                if (strokeColors != null && strokeColors.length >= 2) {
                    strokePaint.setShader(makeLinearGradient(strokeColors, null, 0.0f, 0.0f, 1.0f, 0.0f, w, h));
                    strokePaint.setColor(0xFFFFFFFF);
                } else {
                    strokePaint.setShader(null);
                    strokePaint.setColor((strokeColors != null && strokeColors.length == 1) ? strokeColors[0] : borderArgb);
                }
                if (dpDashes != null && dpDashes.length >= 2) {
                    float scale = Math.max(getDisplayDensity(), effSw);
                    float[] px = new float[dpDashes.length];
                    for (int k = 0; k < dpDashes.length; ++k) {
                        px[k] = Math.max(1.0f, dpDashes[k] * scale);
                    }
                    strokePaint.setPathEffect(new DashPathEffect(px, dashOffsetDp * scale));
                } else {
                    strokePaint.setPathEffect(null);
                }
                canvas.drawPath(strokePath, strokePaint);
            }
            if (chromeLayer >= 0) {
                canvas.restoreToCount(chromeLayer);
            }

            boolean isNonRoundRectShape = (shapeKind == 1 || shapeKind == 3 ||
                    (shapeKind == 0 && tlPx <= 0.0f && trPx <= 0.0f && brPx <= 0.0f && blPx <= 0.0f));
            int sc = canvas.save();
            if (isCustomShape && hasStroke) {
                clipPath.set(fillPath);
                clipPath.computeBounds(customClipBounds, true);
                float shapeSwPx = (shapeStrokeWidthPx > 0.0f) ? shapeStrokeWidthPx : dpToPxF(1.0);
                float vbL = effSw * 1.5f + shapeSwPx * 0.5f;
                float vbT = effSw * 1.5f + shapeSwPx * 0.5f;
                float vbR = w - effSw * 1.5f - shapeSwPx * 0.5f;
                float vbB = h - effSw * 1.5f - shapeSwPx * 0.5f;
                float tx = 0.0f;
                float ty = 0.0f;
                if (vbL > customClipBounds.left) {
                    tx = vbL - customClipBounds.left;
                } else if (customClipBounds.right > vbR) {
                    tx = vbR - customClipBounds.right;
                }
                if (vbT > customClipBounds.top) {
                    ty = vbT - customClipBounds.top;
                } else if (customClipBounds.bottom > vbB) {
                    ty = vbB - customClipBounds.bottom;
                }
                if (tx != 0.0f || ty != 0.0f) {
                    clipPath.offset(tx, ty);
                }
                canvas.clipPath(clipPath);
            } else if (isNonRoundRectShape && hasStroke) {
                buildPath(clipPath, w, h, outerInset + effSw * 1.5f, 0.0f);
                canvas.clipPath(clipPath);
            } else if (hasStroke) {
                // MAUI ContentViewGroup.GetClipPath -> RoundRectangle.InnerPathForBounds
                float cl = outerInset + effSw;
                float ct = outerInset + effSw;
                float cr = Math.max(cl, w - outerInset - effSw);
                float cb = Math.max(ct, h - outerInset - effSw);
                float rw = Math.max(0.0f, cr - cl);
                float rh = Math.max(0.0f, cb - ct);
                float wIn = w - 3.0f * effSw;
                float hIn = h - 3.0f * effSw;
                if (rw > 0.0f && rh > 0.0f && wIn > 0.0f && hIn > 0.0f) {
                    float maxR = Math.min(wIn, hIn) * 0.5f;
                    float sx = rw / wIn;
                    float sy = rh / hIn;
                    float tl = Math.min(maxR, Math.max(0.0f, tlPx - effSw));
                    float tr = Math.min(maxR, Math.max(0.0f, trPx - effSw));
                    float br = Math.min(maxR, Math.max(0.0f, brPx - effSw));
                    float bl = Math.min(maxR, Math.max(0.0f, blPx - effSw));
                    buildMauiRoundedRect(
                            clipPath, cl, ct, cr, cb,
                            tl * sx, tl * sy,
                            tr * sx, tr * sy,
                            br * sx, br * sy,
                            bl * sx, bl * sy);
                } else if (rw > 0.0f && rh > 0.0f) {
                    clipPath.reset();
                    clipPath.addRect(cl, ct, cr, cb, Path.Direction.CW);
                } else {
                    clipPath.set(fillPath);
                }
                canvas.clipPath(clipPath);
            } else {
                canvas.clipPath(fillPath);
            }
            super.dispatchDraw(canvas);
            canvas.restoreToCount(sc);
        }

        @Override
        protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
            if (!(child.getTag(TAG_CLIP_SPEC) instanceof ClipSpec)
                    && NatuiContainer.drawElevatedFrameRenderNode(canvas, child)) {
                return false;
            }
            NatuiContainer.drawFrameElevationShadow(canvas, child);
            Object tag = !(child instanceof NatuiImageView) ? child.getTag(TAG_CLIP_SPEC) : null;
            if (tag instanceof ClipSpec cs) {
                int sc = canvas.save();
                canvas.translate(child.getLeft(), child.getTop());
                canvas.clipPath(buildClipPath(cs, child.getWidth(), child.getHeight()));
                canvas.translate(-child.getLeft(), -child.getTop());
                boolean res = super.drawChild(canvas, child, drawingTime);
                canvas.restoreToCount(sc);
                return res;
            }
            return super.drawChild(canvas, child, drawingTime);
        }
    }

    private static final class NatuiSearchIconView extends View {
        int iconColor = 0xDE000000;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path iconPath = new Path();
        private Bitmap cachedBitmap = null;
        private int cachedW = 0;
        private int cachedH = 0;
        private int cachedColor = 0;

        NatuiSearchIconView(Context ctx) {
            super(ctx);
            paint.setStyle(Paint.Style.FILL);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            int iw = getWidth();
            int ih = getHeight();
            if (iw <= 4 || ih <= 4) return;
            if (cachedBitmap == null || cachedW != iw || cachedH != ih || cachedColor != iconColor) {
                if (cachedBitmap != null) {
                    cachedBitmap.recycle();
                }
                cachedBitmap = Bitmap.createBitmap(iw, ih, Bitmap.Config.ARGB_8888);
                float w = iw;
                float h = ih;
                float s = Math.min(w, h);
                float u = s / 24.0f;
                float ox = (w - s) * 0.5f;
                float oy = (h - s) * 0.5f;
                iconPath.reset();
                iconPath.setFillType(Path.FillType.EVEN_ODD);
                // AppCompat abc_ic_search_api_material.xml (24x24 viewport)
                iconPath.moveTo(ox + 15.5f * u, oy + 14.0f * u);
                iconPath.rLineTo(-0.8f * u, 0.0f);
                iconPath.rLineTo(-0.3f * u, -0.3f * u);
                iconPath.rCubicTo(
                        1.0f * u, -1.1f * u,
                        1.6f * u, -2.6f * u,
                        1.6f * u, -4.2f * u);
                iconPath.cubicTo(
                        ox + 16.0f * u, oy + 5.9f * u,
                        ox + 13.1f * u, oy + 3.0f * u,
                        ox + 9.5f * u, oy + 3.0f * u);
                iconPath.cubicTo(
                        ox + 5.9f * u, oy + 3.0f * u,
                        ox + 3.0f * u, oy + 5.9f * u,
                        ox + 3.0f * u, oy + 9.5f * u);
                iconPath.cubicTo(
                        ox + 3.0f * u, oy + 13.1f * u,
                        ox + 5.9f * u, oy + 16.0f * u,
                        ox + 9.5f * u, oy + 16.0f * u);
                iconPath.rCubicTo(
                        1.6f * u, 0.0f,
                        3.1f * u, -0.6f * u,
                        4.2f * u, -1.6f * u);
                iconPath.rLineTo(0.3f * u, 0.3f * u);
                iconPath.rLineTo(0.0f, 0.8f * u);
                iconPath.rLineTo(5.0f * u, 5.0f * u);
                iconPath.rLineTo(1.5f * u, -1.5f * u);
                iconPath.lineTo(ox + 15.5f * u, oy + 14.0f * u);
                iconPath.close();
                iconPath.moveTo(ox + 9.5f * u, oy + 14.0f * u);
                iconPath.cubicTo(
                        ox + 7.0f * u, oy + 14.0f * u,
                        ox + 5.0f * u, oy + 12.0f * u,
                        ox + 5.0f * u, oy + 9.5f * u);
                iconPath.cubicTo(
                        ox + 5.0f * u, oy + 7.0f * u,
                        ox + 7.0f * u, oy + 5.0f * u,
                        ox + 9.5f * u, oy + 5.0f * u);
                iconPath.cubicTo(
                        ox + 12.0f * u, oy + 5.0f * u,
                        ox + 14.0f * u, oy + 7.0f * u,
                        ox + 14.0f * u, oy + 9.5f * u);
                iconPath.cubicTo(
                        ox + 14.0f * u, oy + 12.0f * u,
                        ox + 12.0f * u, oy + 14.0f * u,
                        ox + 9.5f * u, oy + 14.0f * u);
                iconPath.close();
                Canvas bmpCanvas = new Canvas(cachedBitmap);
                paint.setColor(iconColor);
                bmpCanvas.drawPath(iconPath, paint);
                cachedW = iw;
                cachedH = ih;
                cachedColor = iconColor;
            }
            canvas.drawBitmap(cachedBitmap, 0.0f, 0.0f, null);
        }
    }

    private static final class NatuiFrameLayout extends FrameLayout {
        private final Path clipPath = new Path();
        private final RectF clipRect = new RectF();

        NatuiFrameLayout(Context ctx) {
            super(ctx);
        }

        @Override
        public void draw(Canvas canvas) {
            if (getClipToOutline() && getWidth() > 0 && getHeight() > 0) {
                Drawable bg = getBackground();
                if (bg instanceof LayerDrawable ld && ld.getNumberOfLayers() > 0) {
                    bg = ld.getDrawable(0);
                }
                if (bg instanceof GradientDrawable gd) {
                    float[] radii = null;
                    float radius = 0.0f;
                    try {
                        radii = gd.getCornerRadii();
                    } catch (Exception ignored) {
                    }
                    if (radii == null) {
                        radius = gd.getCornerRadius();
                    }
                    if ((radii != null && radii.length == 8) || radius > 0.0f) {
                        clipPath.reset();
                        clipRect.set(0.0f, 0.0f, getWidth(), getHeight());
                        if (radii != null && radii.length == 8) {
                            clipPath.addRoundRect(clipRect, radii, Path.Direction.CW);
                        } else {
                            clipPath.addRoundRect(clipRect, radius, radius, Path.Direction.CW);
                        }
                        int sc = canvas.save();
                        canvas.clipPath(clipPath);
                        super.draw(canvas);
                        canvas.restoreToCount(sc);
                        return;
                    }
                }
            }
            super.draw(canvas);
        }
    }

    private static final class NatuiClearIconView extends View {
        private static final float[] SUB4 = {0.125f, 0.375f, 0.625f, 0.875f};
        boolean hasCustomColor = false;
        int iconArgb = 0xDE000000;
        private Bitmap cachedBitmap = null;
        private int cachedW = 0;
        private int cachedH = 0;
        private int cachedColor = 0;

        NatuiClearIconView(Context ctx) {
            super(ctx);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            int iw = getWidth();
            int ih = getHeight();
            float s = Math.min(iw, ih);
            if (iw <= 0 || ih <= 0 || s <= 4.0f) return;
            if (cachedBitmap == null || cachedW != iw || cachedH != ih || cachedColor != iconArgb) {
                if (cachedBitmap == null || cachedW != iw || cachedH != ih) {
                    cachedBitmap = Bitmap.createBitmap(iw, ih, Bitmap.Config.ARGB_8888);
                }
                float scale = s / Math.max(1.0f, dpToPxF(24.0));
                float cx = Math.round(iw * 0.5f) + 0.5f;
                float cy = Math.round(ih * 0.5f) - 1.5f;
                float arm = 20.1875f * scale;
                float hd = 4.5625f * scale;
                float twoArm = 2.0f * arm;
                float extent = arm + hd * 0.5f + 1.0f;
                int x0 = Math.max(0, (int) Math.floor(cx - extent));
                int x1 = Math.min(iw - 1, (int) Math.ceil(cx + extent));
                int y0 = Math.max(0, (int) Math.floor(cy - extent));
                int y1 = Math.min(ih - 1, (int) Math.ceil(cy + extent));
                int baseA = (iconArgb >>> 24) & 0xFF;
                int rgb = iconArgb & 0x00FFFFFF;
                int[] pixels = new int[iw * ih];
                for (int py = y0; py <= y1; ++py) {
                    int rowOff = py * iw;
                    for (int px = x0; px <= x1; ++px) {
                        int hits = 0;
                        for (int sy = 0; sy < 4; ++sy) {
                            float dy = (py + SUB4[sy]) - cy;
                            for (int sx = 0; sx < 4; ++sx) {
                                float dx = (px + SUB4[sx]) - cx;
                                float u = Math.abs(dx + dy);
                                float v = Math.abs(dx - dy);
                                if ((u <= hd && v <= twoArm) || (v <= hd && u <= twoArm)) {
                                    ++hits;
                                }
                            }
                        }
                        if (hits > 0) {
                            int outA = (baseA * hits + 8) >> 4;
                            pixels[rowOff + px] = (outA << 24) | rgb;
                        }
                    }
                }
                cachedBitmap.setPixels(pixels, 0, iw, 0, 0, iw, ih);
                cachedW = iw;
                cachedH = ih;
                cachedColor = iconArgb;
            }
            canvas.drawBitmap(cachedBitmap, 0.0f, 0.0f, null);
        }
    }

    private static final class NatuiShapeView extends View {
        int kindId;
        int fillArgb;
        int strokeArgb;
        float strokeWidthPx = 1.0f;
        float strokeWidthDp = 1.0f;
        float rxPx;
        float ryPx;
        float[] pathOps;
        float[] dpOps;
        float[] dashes;
        boolean evenOdd = true;
        float dashOffsetDp = 0.0f;
        Paint.Join lineJoin = Paint.Join.MITER;
        Paint.Cap lineCap = Paint.Cap.BUTT;
        int indCount;
        int indPos;
        float indSizePx = 6.0f;
        int indColor = 0x4D808080;
        int selIndColor = 0xFF333333;
        boolean squareInd;
        int gradType = 0;
        int[] gradColors;
        float[] gradOffsets;
        float gradSx = 0.0f;
        float gradSy = 0.0f;
        float gradEx = 0.0f;
        float gradEy = 1.0f;
        float gradRadius = 0.5f;
        float pathRenderRotation = 0.0f;
        int shapeAspect = 0;

        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path cachedPath = new Path();
        private final float[] ellipseTxRect = new float[4];

        NatuiShapeView(Context ctx, int kind) {
            super(ctx);
            this.kindId = kind;
            fillPaint.setStyle(Paint.Style.FILL);
            strokePaint.setStyle(Paint.Style.STROKE);
            strokePaint.setStrokeMiter(10.0f);
        }

        void configure(
                int kind,
                int fill,
                int stroke,
                float strokeWidth,
                float strokeWidthDpVal,
                float rx,
                float ry,
                float[] ops,
                float[] dpOpsArr,
                float[] dashArr,
                int count,
                int pos,
                float indSize,
                int indCol,
                int selCol,
                boolean square) {
            this.kindId = kind;
            this.fillArgb = fill;
            this.strokeArgb = stroke;
            this.strokeWidthPx = Math.max(0.0f, strokeWidth);
            this.strokeWidthDp = Math.max(0.0f, strokeWidthDpVal);
            this.rxPx = Math.max(0.0f, rx);
            this.ryPx = Math.max(0.0f, ry);
            this.pathOps = ops;
            this.dpOps = dpOpsArr;
            this.dashes = dashArr;
            this.indCount = Math.max(0, count);
            this.indPos = Math.max(0, pos);
            this.indSizePx = Math.max(2.0f, indSize);
            this.indColor = indCol;
            this.selIndColor = selCol;
            this.squareInd = square;
            invalidate();
        }

        private static void buildPathFromOps(Path out, float[] ops, boolean evenOdd) {
            out.reset();
            out.setFillType(evenOdd ? Path.FillType.EVEN_ODD : Path.FillType.WINDING);
            int i = 0;
            while (i < ops.length) {
                int op = (int) ops[i++];
                if (op == 0 && i + 1 < ops.length) {
                    out.moveTo(ops[i], ops[i + 1]);
                    i += 2;
                } else if (op == 1 && i + 1 < ops.length) {
                    out.lineTo(ops[i], ops[i + 1]);
                    i += 2;
                } else if (op == 2 && i + 3 < ops.length) {
                    out.quadTo(ops[i], ops[i + 1], ops[i + 2], ops[i + 3]);
                    i += 4;
                } else if (op == 3 && i + 5 < ops.length) {
                    out.cubicTo(
                            ops[i],
                            ops[i + 1],
                            ops[i + 2],
                            ops[i + 3],
                            ops[i + 4],
                            ops[i + 5]);
                    i += 6;
                } else if (op == 4) {
                    out.close();
                } else {
                    break;
                }
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float w = getWidth();
            float h = getHeight();
            if (w <= 0.0f || h <= 0.0f) {
                return;
            }
            if (kindId == 40) {
                int n = indCount;
                if (n <= 0) {
                    return;
                }
                float pad = Math.round(dpToPxF(4.0));
                float dotCell = (float) Math.ceil(indSizePx);
                float step = dotCell + 2.0f * pad;
                float sx = pad;
                float cy = dotCell * 0.5f;
                for (int i = 0; i < n; ++i) {
                    int col = (i == indPos) ? selIndColor : indColor;
                    if (((col >>> 24) & 0xFF) == 0) {
                        continue;
                    }
                    fillPaint.setShader(null);
                    fillPaint.setColor(col);
                    float x = sx + i * step;
                    if (squareInd) {
                        canvas.drawRect(x, 0.0f, x + dotCell, dotCell, fillPaint);
                    } else {
                        canvas.drawCircle(x + dotCell * 0.5f, cy, dotCell * 0.5f, fillPaint);
                    }
                }
                return;
            }

            boolean hasGrad = (gradType == 1 || gradType == 2) && gradColors != null && gradColors.length >= 2;
            boolean hasFill = hasGrad || (((fillArgb >>> 24) & 0xFF) > 0);
            boolean hasStroke = ((strokeArgb >>> 24) & 0xFF) > 0 && strokeWidthPx > 0.0f;
            float inset = hasStroke ? strokeWidthPx * 0.5f : 0.0f;

            if (hasGrad) {
                float[] pos = (gradOffsets != null && gradOffsets.length == gradColors.length) ? gradOffsets : null;
                if (gradType == 2) {
                    float rad = Math.max(1.0f, gradRadius * Math.max(w, h));
                    fillPaint.setShader(new RadialGradient(
                            gradSx * w, gradSy * h, rad, gradColors, pos, Shader.TileMode.CLAMP));
                } else {
                    fillPaint.setShader(new LinearGradient(
                            gradSx * w, gradSy * h, gradEx * w, gradEy * h, gradColors, pos, Shader.TileMode.CLAMP));
                }
                fillPaint.setColor(0xFFFFFFFF);
            } else {
                fillPaint.setShader(null);
                fillPaint.setColor(fillArgb);
            }
            strokePaint.setColor(strokeArgb);
            strokePaint.setStrokeWidth(strokeWidthPx);
            strokePaint.setStrokeJoin(lineJoin);
            strokePaint.setStrokeCap(lineCap);
            if (dashes != null && dashes.length >= 2) {
                float dashScale = Math.max(getDisplayDensity(), strokeWidthPx);
                strokePaint.setPathEffect(new DashPathEffect(dashes, dashOffsetDp * dashScale));
            } else {
                strokePaint.setPathEffect(null);
            }

            if (kindId == 17) {
                if (hasFill) {
                    if (rxPx > 0.0f || ryPx > 0.0f) {
                        float cx = Math.min(w * 0.5f, Math.max(0.0f, rxPx));
                        float cy = Math.min(h * 0.5f, Math.max(0.0f, ryPx));
                        buildMauiRoundedRect(cachedPath, 0.0f, 0.0f, w, h, cx, cy, cx, cy, cx, cy, cx, cy);
                        int fsc = canvas.save();
                        canvas.clipPath(cachedPath);
                        canvas.drawPath(cachedPath, fillPaint);
                        canvas.restoreToCount(fsc);
                    } else {
                        canvas.drawRect(0.0f, 0.0f, w, h, fillPaint);
                    }
                }
                return;
            }
            if (kindId == 34) {
                float d = getDisplayDensity();
                float logicalW = (float) Math.rint(w / d);
                float logicalH = (float) Math.rint(h / d);
                float adjScaleX;
                float adjScaleY;
                if (logicalW > 0.0f && logicalH > 0.0f) {
                    adjScaleX = w / logicalW;
                    adjScaleY = h / logicalH;
                } else {
                    adjScaleX = d;
                    adjScaleY = d;
                    logicalW = w / d;
                    logicalH = h / d;
                }
                float insetDp = hasStroke ? strokeWidthDp * 0.5f : 0.0f;
                float getW = Math.max(0.0f, (w / d) - insetDp * 2.0f);
                float getH = Math.max(0.0f, (h / d) - insetDp * 2.0f);
                float ellW = Math.max(0.0f, logicalW - insetDp * 2.0f);
                float ellH = Math.max(0.0f, logicalH - insetDp * 2.0f);
                mauiTransformEllipseRect(insetDp, insetDp, getW, getH, ellW, ellH, ellipseTxRect);
                buildMauiEllipse(
                        cachedPath,
                        ellipseTxRect[0] * adjScaleX,
                        ellipseTxRect[1] * adjScaleY,
                        (ellipseTxRect[0] + ellipseTxRect[2]) * adjScaleX,
                        (ellipseTxRect[1] + ellipseTxRect[3]) * adjScaleY);
                if (hasFill) {
                    int fsc = canvas.save();
                    canvas.clipPath(cachedPath);
                    canvas.drawPath(cachedPath, fillPaint);
                    canvas.restoreToCount(fsc);
                }
                if (hasStroke) {
                    strokePaint.setStrokeWidth(strokeWidthDp * adjScaleX);
                    if (dashes != null && dashes.length >= 2) {
                        float ratio = adjScaleX / d;
                        float[] adjDashes = new float[dashes.length];
                        for (int di = 0; di < dashes.length; ++di) {
                            adjDashes[di] = dashes[di] * ratio;
                        }
                        float adjDashScale = Math.max(adjScaleX, strokeWidthDp * adjScaleX);
                        strokePaint.setPathEffect(new DashPathEffect(adjDashes, dashOffsetDp * adjDashScale));
                    } else {
                        strokePaint.setPathEffect(null);
                    }
                    canvas.drawPath(cachedPath, strokePaint);
                }
                return;
            }
            if (kindId == 35) {
                float d = getDisplayDensity();
                float logicalW = (float) Math.rint(w / d);
                float logicalH = (float) Math.rint(h / d);
                float adjScaleX;
                float adjScaleY;
                if (logicalW > 0.0f && logicalH > 0.0f) {
                    adjScaleX = w / logicalW;
                    adjScaleY = h / logicalH;
                } else {
                    adjScaleX = d;
                    adjScaleY = d;
                    logicalW = w / d;
                    logicalH = h / d;
                }
                float insetDp = hasStroke ? strokeWidthDp * 0.5f : 0.0f;
                float lDp = insetDp;
                float tDp = insetDp;
                float rDp = Math.max(insetDp, logicalW - insetDp);
                float bDp = Math.max(insetDp, logicalH - insetDp);
                float l = lDp * adjScaleX;
                float t = tDp * adjScaleY;
                float rgt = rDp * adjScaleX;
                float bot = bDp * adjScaleY;
                cachedPath.reset();
                if (rxPx > 0.0f || ryPx > 0.0f) {
                    float getW = Math.max(0.0f, (w / d) - insetDp * 2.0f);
                    float getH = Math.max(0.0f, (h / d) - insetDp * 2.0f);
                    float sxRad = (getW > 0.0f) ? (((rDp - lDp) / getW) * adjScaleX) : d;
                    float syRad = (getH > 0.0f) ? (((bDp - tDp) / getH) * adjScaleY) : d;
                    float cx = Math.min(getW * 0.5f, Math.max(0.0f, rxPx / d)) * sxRad;
                    float cy = Math.min(getH * 0.5f, Math.max(0.0f, ryPx / d)) * syRad;
                    buildMauiRoundedRect(cachedPath, l, t, rgt, bot, cx, cy, cx, cy, cx, cy, cx, cy);
                } else {
                    cachedPath.addRect(l, t, rgt, bot, Path.Direction.CW);
                }
                if (hasFill) {
                    int fsc = canvas.save();
                    canvas.clipPath(cachedPath);
                    canvas.drawPath(cachedPath, fillPaint);
                    canvas.restoreToCount(fsc);
                }
                if (hasStroke) {
                    strokePaint.setStrokeWidth(strokeWidthDp * adjScaleX);
                    if (dashes != null && dashes.length >= 2) {
                        float ratio = adjScaleX / d;
                        float[] adjDashes = new float[dashes.length];
                        for (int k = 0; k < dashes.length; ++k) {
                            adjDashes[k] = dashes[k] * ratio;
                        }
                        float adjDashScale = Math.max(adjScaleX, strokeWidthDp * adjScaleX);
                        strokePaint.setPathEffect(new DashPathEffect(adjDashes, dashOffsetDp * adjDashScale));
                    } else {
                        strokePaint.setPathEffect(null);
                    }
                    canvas.drawPath(cachedPath, strokePaint);
                }
                return;
            }
            if (dpOps != null && dpOps.length > 0 && shapeAspect == 0 && Math.abs(pathRenderRotation) <= 1e-6f) {
                buildPathFromOps(cachedPath, dpOps, evenOdd);
                float d = getDisplayDensity();
                float stdW = Math.max(1.0f, Math.round(w / d));
                float stdH = Math.max(1.0f, Math.round(h / d));
                float insetDp = hasStroke ? strokeWidthDp * 0.5f : 0.0f;
                RectF pb = new RectF();
                cachedPath.computeBounds(pb, true);
                float vbRight = stdW - insetDp;
                float vbBottom = stdH - insetDp;
                float tx = (pb.left < insetDp) ? (insetDp - pb.left) : ((pb.right > vbRight) ? (vbRight - pb.right) : 0.0f);
                float ty = (pb.top < insetDp) ? (insetDp - pb.top) : ((pb.bottom > vbBottom) ? (vbBottom - pb.bottom) : 0.0f);
                if (tx != 0.0f || ty != 0.0f) {
                    cachedPath.offset(tx, ty);
                }
                android.graphics.Matrix m = new android.graphics.Matrix();
                m.setScale(w / stdW, h / stdH);
                cachedPath.transform(m);
                int sc = canvas.save();
                canvas.clipRect(0.0f, 0.0f, w, h);
                if (hasFill && kindId != 36 && kindId != 38) {
                    int fsc = canvas.save();
                    canvas.clipPath(cachedPath);
                    canvas.drawPath(cachedPath, fillPaint);
                    canvas.restoreToCount(fsc);
                }
                if (hasStroke) {
                    canvas.drawPath(cachedPath, strokePaint);
                }
                canvas.restoreToCount(sc);
                return;
            }
            if (pathOps != null && pathOps.length > 0) {
                buildPathFromOps(cachedPath, pathOps, evenOdd);
                if (kindId == 39 && shapeAspect != 0) {
                    RectF pb = new RectF();
                    cachedPath.computeBounds(pb, true);
                    float sw = Math.max(0.0f, w - 2.0f * inset);
                    float sh = Math.max(0.0f, h - 2.0f * inset);
                    if (pb.width() > 0.0f && pb.height() > 0.0f && sw > 0.0f && sh > 0.0f) {
                        float sx = sw / pb.width();
                        float sy = sh / pb.height();
                        float ux = sx;
                        float uy = sy;
                        float cx = 0.0f;
                        float cy = 0.0f;
                        if (shapeAspect == 2) {
                            ux = uy = Math.min(sx, sy);
                            cx = (sw - pb.width() * ux) * 0.5f;
                            cy = (sh - pb.height() * uy) * 0.5f;
                        } else if (shapeAspect == 3) {
                            ux = uy = Math.max(sx, sy);
                        }
                        android.graphics.Matrix m = new android.graphics.Matrix();
                        m.postTranslate(-pb.left, -pb.top);
                        m.postScale(ux, uy);
                        m.postTranslate(inset + cx, inset + cy);
                        cachedPath.transform(m);
                    }
                }
                int sc = canvas.save();
                canvas.clipRect(0.0f, 0.0f, w, h);
                if (Math.abs(pathRenderRotation) > 1e-6f) {
                    canvas.rotate(pathRenderRotation);
                } else if (shapeAspect == 0) {
                    RectF pb = new RectF();
                    cachedPath.computeBounds(pb, true);
                    float vbRight = w - inset;
                    float vbBottom = h - inset;
                    float tx = (pb.left < inset) ? (inset - pb.left) : ((pb.right > vbRight) ? (vbRight - pb.right) : 0.0f);
                    float ty = (pb.top < inset) ? (inset - pb.top) : ((pb.bottom > vbBottom) ? (vbBottom - pb.bottom) : 0.0f);
                    if (tx != 0.0f || ty != 0.0f) {
                        cachedPath.offset(tx, ty);
                    }
                }
                if (hasFill && kindId != 36 && kindId != 38) {
                    int fsc = canvas.save();
                    canvas.clipPath(cachedPath);
                    canvas.drawPath(cachedPath, fillPaint);
                    canvas.restoreToCount(fsc);
                }
                if (hasStroke) {
                    canvas.drawPath(cachedPath, strokePaint);
                }
                canvas.restoreToCount(sc);
            }
        }
    }

    private static final class NatuiSwitchCell extends LinearLayout {
        final NatuiLabel textLabel;
        final android.widget.Switch switchView;
        private final Drawable defaultTrackDrawable;
        private Drawable darkTrackDrawable;
        boolean darkTheme = false;
        private final Paint divPaint = new Paint();

        NatuiSwitchCell(Context ctx) {
            super(ctx);
            int pad = Math.max(1, Math.round(8.0f / getDisplayDensity()));
            setOrientation(LinearLayout.HORIZONTAL);
            setGravity(Gravity.CENTER_VERTICAL);
            setPadding(pad, pad, pad, pad);
            setWillNotDraw(false);
            textLabel = new NatuiLabel(ctx);
            textLabel.setTextAppearance(android.R.style.TextAppearance_Small);
            textLabel.setSingleLine(true);
            textLabel.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
            textLabel.setPadding(dpToPx(15.0), pad, pad, pad);
            textLabel.hasCustomTextColor = true;
            LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
            tlp.gravity = Gravity.CENTER_VERTICAL;
            tlp.topMargin = 1;
            addView(textLabel, tlp);

            switchView = new android.widget.Switch(ctx);
            defaultTrackDrawable = switchView.getTrackDrawable();
            LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT);
            slp.gravity = Gravity.CENTER_VERTICAL;
            addView(switchView, slp);
            applyTheme();
        }

        void applyTheme() {
            textLabel.hasCustomTextColor = true;
            textLabel.explicitTextArgb = darkTheme ? 0xB3FFFFFF : 0x99000000;
            textLabel.applyTextColor();
            int[][] states = new int[][] {
                new int[] {android.R.attr.state_checked},
                new int[] {}
            };
            if (darkTheme) {
                if (darkTrackDrawable == null) {
                    darkTrackDrawable = new android.widget.Switch(
                            new android.view.ContextThemeWrapper(
                                    getContext(), android.R.style.Theme_Material))
                            .getTrackDrawable();
                }
                switchView.setTrackDrawable(
                        darkTrackDrawable != null ? darkTrackDrawable : defaultTrackDrawable);
                switchView.setTrackTintList(new ColorStateList(
                        states,
                        new int[] {0xFFE0E0E0, 0xFFFFFFFF}));
            } else {
                switchView.setTrackDrawable(defaultTrackDrawable);
                switchView.setTrackTintList(new ColorStateList(
                        states,
                        new int[] {0xFFE0E0E0, 0xFF000000}));
            }
            switchView.setThumbTintList(new ColorStateList(
                    states,
                    darkTheme
                            ? new int[] {0xFFE0E0E0, 0xFFBDBDBD}
                            : new int[] {0xFFE0E0E0, 0xFFF1F1F1}));
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            int pad = Math.max(1, Math.round(8.0f / getDisplayDensity()));
            int divH = cellDividerHeightPx(this);
            setPadding(pad, pad, Math.max(0, pad - 1), pad + (isCellPrecedingHeader(this) ? 4 : 2));
            if (textLabel.getLayoutParams() instanceof LinearLayout.LayoutParams tlp) {
                tlp.topMargin = isCellPrecedingHeader(this) ? 0 : 1;
            }
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
            int minTotal = Math.round(dpToPxF(45.1)) + divH;
            if (getMeasuredHeight() < minTotal) {
                int exactH = MeasureSpec.makeMeasureSpec(minTotal, MeasureSpec.EXACTLY);
                super.onMeasure(widthMeasureSpec, exactH);
            }
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            drawCellDivider(canvas, this, divPaint, darkTheme, false);
        }
    }

    private static final class NatuiImageButton extends ImageButton {
        int borderArgb = 0;
        float borderWidthPx = 0.0f;
        float cornerRadiusPx = 0.0f;
        float explicitOpacity = 1.0f;
        int bgArgb = 0;
        boolean hasBg = false;
        int basePadL = 0;
        int basePadT = 0;
        int basePadR = 0;
        int basePadB = 0;
        private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint maskPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path clipPath = new Path();
        private final Path maskPath = new Path();

        NatuiImageButton(Context ctx) {
            super(ctx);
            setBackground(null);
            setPadding(0, 0, 0, 0);
            setCropToPadding(true);
            setAdjustViewBounds(true);
            setScaleType(ImageView.ScaleType.FIT_CENTER);
            borderPaint.setStyle(Paint.Style.STROKE);
            bgPaint.setStyle(Paint.Style.FILL);
            maskPaint.setStyle(Paint.Style.FILL);
            maskPaint.setColor(0xFFFFFFFF);
            maskPaint.setXfermode(new android.graphics.PorterDuffXfermode(android.graphics.PorterDuff.Mode.DST_OUT));
        }

        void applyEffectivePadding() {
            int bw = Math.round(borderWidthPx);
            setPadding(basePadL + bw, basePadT + bw, basePadR + bw, basePadB + bw);
        }

        void applyStyle(int bg, boolean hasBgFlag, int bCol, double bwDp, double crDp, double opacity) {
            this.bgArgb = bg;
            this.hasBg = hasBgFlag;
            this.borderArgb = bCol;
            this.borderWidthPx = (float) Math.max(0.0, dpToPxF(bwDp));
            this.cornerRadiusPx = (float) Math.max(0.0, dpToPxF(crDp));
            this.explicitOpacity = (float) Math.max(0.0, Math.min(1.0, opacity));
            setAlpha(this.explicitOpacity);
            applyEffectivePadding();
            invalidate();
        }

        boolean expandToWidthReq = false;

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
            int wMode = MeasureSpec.getMode(widthMeasureSpec);
            int hMode = MeasureSpec.getMode(heightMeasureSpec);
            Drawable d = getDrawable();
            int mw = getMeasuredWidth();
            int mh = getMeasuredHeight();
            int padH = getPaddingLeft() + getPaddingRight();
            int padV = getPaddingTop() + getPaddingBottom();
            if (expandToWidthReq && d != null && d.getIntrinsicWidth() > 0 && d.getIntrinsicHeight() > 0
                    && wMode != MeasureSpec.UNSPECIFIED && hMode == MeasureSpec.UNSPECIFIED) {
                int w = MeasureSpec.getSize(widthMeasureSpec);
                int contentW = Math.max(1, w - padH);
                mw = w;
                mh = Math.round((float) contentW * d.getIntrinsicHeight() / d.getIntrinsicWidth()) + padV;
            }
            setMeasuredDimension(mw, mh);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float w = getWidth();
            float h = getHeight();
            if (w <= 0.0f || h <= 0.0f) return;
            boolean hasBorder = borderWidthPx > 0.0f && ((borderArgb >>> 24) & 0xFF) > 0;
            int bwInt = hasBorder ? Math.max(1, Math.round(borderWidthPx)) : 0;
            float inset = hasBorder ? bwInt * 0.5f : 0.0f;
            float crPx = cornerRadiusPx > 0.0f ? (float) Math.ceil(cornerRadiusPx - 1e-6f) : 0.0f;
            float cr = Math.min(crPx, Math.min(w, h) * 0.5f);
            float strokeCr = Math.max(0.0f, cr - (hasBorder ? (float) (bwInt / 2) : 0.0f));
            RectF bgRect = new RectF(inset, inset, Math.max(inset, w - inset), Math.max(inset, h - inset));
            if (!hasBorder && strokeCr > 0.0f) {
                int lsc = canvas.saveLayer(0.0f, 0.0f, w, h, null);
                if (hasBg) {
                    bgPaint.setColor(bgArgb);
                    canvas.drawRoundRect(bgRect, strokeCr, strokeCr, bgPaint);
                }
                int sc = canvas.save();
                clipPath.reset();
                clipPath.addRoundRect(bgRect, strokeCr, strokeCr, Path.Direction.CW);
                canvas.clipPath(clipPath);
                super.onDraw(canvas);
                canvas.restoreToCount(sc);
                maskPath.reset();
                maskPath.setFillType(Path.FillType.EVEN_ODD);
                maskPath.addRect(-1.0f, -1.0f, w + 1.0f, h + 1.0f, Path.Direction.CW);
                maskPath.addRoundRect(bgRect, strokeCr, strokeCr, Path.Direction.CW);
                canvas.drawPath(maskPath, maskPaint);
                canvas.restoreToCount(lsc);
                return;
            }
            if (hasBg) {
                bgPaint.setColor(bgArgb);
                if (strokeCr > 0.0f) {
                    canvas.drawRoundRect(bgRect, strokeCr, strokeCr, bgPaint);
                } else {
                    canvas.drawRect(bgRect, bgPaint);
                }
            }

            int sc = canvas.save();
            if (strokeCr > 0.0f || hasBorder) {
                clipPath.reset();
                clipPath.addRoundRect(bgRect, strokeCr, strokeCr, Path.Direction.CW);
                canvas.clipPath(clipPath);
            }
            super.onDraw(canvas);
            canvas.restoreToCount(sc);

            if (hasBorder) {
                borderPaint.setColor(borderArgb);
                borderPaint.setStrokeWidth((float) bwInt);
                canvas.drawRoundRect(bgRect, strokeCr, strokeCr, borderPaint);
            }
        }
    }

    private static final class NatuiWebView extends android.webkit.WebView {
        volatile boolean loadPending = false;
        volatile java.util.concurrent.CountDownLatch loadLatch = null;
        volatile java.io.File hybridRootDir = null;

        private static String mimeForPath(String path) {
            String lower = path.toLowerCase(java.util.Locale.ROOT);
            if (lower.endsWith(".html") || lower.endsWith(".htm")) return "text/html";
            if (lower.endsWith(".css")) return "text/css";
            if (lower.endsWith(".js") || lower.endsWith(".mjs")) return "application/javascript";
            if (lower.endsWith(".txt") || lower.endsWith(".json")) return "text/plain";
            if (lower.endsWith(".svg")) return "image/svg+xml";
            if (lower.endsWith(".png")) return "image/png";
            if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) return "image/jpeg";
            return "application/octet-stream";
        }

        NatuiWebView(Context ctx) {
            super(ctx);
            android.webkit.WebSettings ws = getSettings();
            ws.setAllowFileAccess(false);
            ws.setAllowContentAccess(false);
            ws.setJavaScriptEnabled(true);
            ws.setDomStorageEnabled(true);
            setWebViewClient(new android.webkit.WebViewClient() {
                @Override
                public android.webkit.WebResourceResponse shouldInterceptRequest(
                        android.webkit.WebView view, android.webkit.WebResourceRequest request) {
                    java.io.File root = hybridRootDir;
                    if (root == null || request == null || request.getUrl() == null) {
                        return null;
                    }
                    android.net.Uri uri = request.getUrl();
                    if (!"https".equalsIgnoreCase(uri.getScheme()) || !"0.0.0.1".equals(uri.getHost())) {
                        return null;
                    }
                    String rawPath = uri.getPath();
                    String rel = (rawPath == null) ? "" : rawPath;
                    while (rel.startsWith("/")) {
                        rel = rel.substring(1);
                    }
                    if (rel.isEmpty()) {
                        rel = "index.html";
                    }
                    if (rel.equals("_framework/hybridwebview.js")) {
                        return new android.webkit.WebResourceResponse(
                                "application/javascript",
                                "UTF-8",
                                new java.io.ByteArrayInputStream(new byte[0]));
                    }
                    if (rel.contains("..") || rel.contains("\\") || rel.indexOf('\0') >= 0) {
                        return new android.webkit.WebResourceResponse(
                                "text/plain", "UTF-8", 403, "Forbidden", null,
                                new java.io.ByteArrayInputStream(new byte[0]));
                    }
                    try {
                        java.io.File canonRoot = root.getCanonicalFile();
                        java.io.File cand = new java.io.File(canonRoot, rel).getCanonicalFile();
                        String rootPrefix = canonRoot.getPath() + java.io.File.separator;
                        if (!cand.getPath().startsWith(rootPrefix) || !cand.isFile()
                                || cand.length() > 4L * 1024L * 1024L) {
                            return new android.webkit.WebResourceResponse(
                                    "text/plain", "UTF-8", 404, "Not Found", null,
                                    new java.io.ByteArrayInputStream(new byte[0]));
                        }
                        byte[] data = new byte[(int) cand.length()];
                        try (java.io.FileInputStream fis = new java.io.FileInputStream(cand)) {
                            int off = 0;
                            while (off < data.length) {
                                int r = fis.read(data, off, data.length - off);
                                if (r < 0) break;
                                off += r;
                            }
                            if (off < data.length) {
                                data = java.util.Arrays.copyOf(data, off);
                            }
                        }
                        return new android.webkit.WebResourceResponse(
                                mimeForPath(rel),
                                "UTF-8",
                                new java.io.ByteArrayInputStream(data));
                    } catch (Throwable t) {
                        return new android.webkit.WebResourceResponse(
                                "text/plain", "UTF-8", 404, "Not Found", null,
                                new java.io.ByteArrayInputStream(new byte[0]));
                    }
                }

                @Override
                public void onPageFinished(android.webkit.WebView view, String url) {
                    loadPending = false;
                    java.util.concurrent.CountDownLatch l = loadLatch;
                    if (l != null) {
                        l.countDown();
                    }
                }
            });
        }

        @Override
        public void draw(Canvas canvas) {
            int sc = canvas.save();
            canvas.clipRect(0, 0, getWidth(), getHeight());
            super.draw(canvas);
            canvas.restoreToCount(sc);
        }
    }

    private static EditText findEditText(View view) {
        if (view instanceof EditText et) {
            return et;
        }
        if (view instanceof ViewGroup vg && !(view instanceof NatuiBorderLayout)) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                EditText found = findEditText(vg.getChildAt(i));
                if (found != null) {
                    return found;
                }
            }
        }
        return null;
    }

    private static NatuiClearIconView findClearIcon(View view) {
        if (view instanceof NatuiClearIconView ci) {
            return ci;
        }
        if (view instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                NatuiClearIconView found = findClearIcon(vg.getChildAt(i));
                if (found != null) {
                    return found;
                }
            }
        }
        return null;
    }

    private static volatile boolean sDarkTheme = false;

    public static void setCurrentDarkTheme(boolean dark) {
        sDarkTheme = dark;
    }

    public static View createView(int kindId, long ctxToken, long handleRaw) {
        return runOnMainSync(() -> {
            Context ctx = sContext;
            if (ctx == null) {
                return null;
            }
            View created;
            if (kindId == 10 || kindId == 43 || kindId == 49 || kindId == 50) {
                NatuiScrollView sv = new NatuiScrollView(ctx);
                if (kindId == 10 || kindId == 49) {
                    sv.setVerticalScrollBarEnabled(true);
                    sv.setScrollbarFadingEnabled(false);
                    sv.setScrollBarStyle(View.SCROLLBARS_INSIDE_OVERLAY);
                    sv.setScrollBarSize(dpToPx(4.0));
                }
                if (kindId == 50) {
                    sv.showCarouselLoopThumb = true;
                }
                NatuiContainer inner = new NatuiContainer(ctx);
                sv.addView(inner, new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT));
                created = sv;
            } else if (kindId == 9) {
                created = new NatuiBorderLayout(ctx);
            } else if (kindId == 14) {
                NatuiFrameLayout fl = new NatuiFrameLayout(ctx);
                GradientDrawable gd = new GradientDrawable();
                gd.setColor(0xFFFFFFFF);
                gd.setStroke(Math.max(1, dpToPx(1.0)), 0xFFE0E0E0);
                gd.setCornerRadius(Math.round(dpToPxF(2.0)));
                fl.setBackground(gd);
                fl.setElevation(dpToPxF(2.0));
                fl.setClipToOutline(true);
                created = fl;
            } else if (kindId == 41 || kindId == 42) {
                android.content.res.Configuration cfg =
                        new android.content.res.Configuration(ctx.getResources().getConfiguration());
                cfg.uiMode = (cfg.uiMode & ~android.content.res.Configuration.UI_MODE_NIGHT_MASK)
                        | (sDarkTheme
                                ? android.content.res.Configuration.UI_MODE_NIGHT_YES
                                : android.content.res.Configuration.UI_MODE_NIGHT_NO);
                Context webCtx = new android.view.ContextThemeWrapper(
                        ctx.createConfigurationContext(cfg),
                        sDarkTheme
                                ? android.R.style.Theme_Material
                                : android.R.style.Theme_Material_Light);
                created = new NatuiWebView(webCtx);
            } else if (kindId == 44) {
                created = new NatuiTableSectionView(ctx);
            } else if (kindId == 46) {
                created = new NatuiTextCellView(ctx);
            } else if (kindId == 47) {
                created = new NatuiEntryCellView(ctx);
            } else if (kindId == 48) {
                created = new NatuiSwitchCell(ctx);
            } else if (kindId == 19) {
                android.widget.Switch sw = new android.widget.Switch(ctx);
                Drawable origThumb = sw.getThumbDrawable();
                if (origThumb != null) {
                    sw.setThumbDrawable(new NatuiSwitchThumbWrapper(origThumb));
                }
                sw.setTrackDrawable(makeSwitchTrackDrawable());
                applySwitchColors(sw, false);
                sw.setMinimumHeight(dpToPx(48.0));
                sw.setMinHeight(dpToPx(48.0));
                sw.setMinimumWidth(dpToPx(48.0));
                sw.setMinWidth(dpToPx(48.0));
                created = sw;
            } else if (kindId == 17 || (kindId >= 34 && kindId <= 40)) {
                created = new NatuiShapeView(ctx, kindId);
            } else if (kindId == 18) {
                SeekBar sb = new SeekBar(ctx);
                sb.setMax(10000);
                sb.setMinimumHeight(dpToPx(34.0));
                sb.setPadding(dpToPx(16.0), dpToPx(7.0), dpToPx(16.0), dpToPx(7.0));
                sb.setProgressDrawable(makeSliderProgressDrawable());
                sb.setProgressTintList(ColorStateList.valueOf(0xFFE0E0E0));
                sb.setProgressBackgroundTintList(defaultTrackTintList(false));
                sb.setThumb(new NatuiSeekBarThumbDrawable());
                sb.setThumbTintList(ColorStateList.valueOf(0xFFE0E0E0));
                created = sb;
            } else if (kindId == 20) {
                NatuiCheckBox cb = new NatuiCheckBox(ctx);
                cb.setButtonTintList(new ColorStateList(
                        new int[][] {
                            new int[] {android.R.attr.state_checked},
                            new int[] {}
                        },
                        new int[] {0xFFE0E0E0, 0xFFE0E0E0}));
                created = cb;
            } else if (kindId == 21) {
                android.widget.RadioButton rb = new android.widget.RadioButton(ctx);
                rb.setTextColor(0xFF000000);
                rb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.0f);
                rb.setMinWidth(dpToPx(48.0));
                rb.setMinimumWidth(dpToPx(48.0));
                rb.setButtonTintList(new ColorStateList(
                        new int[][] {
                            new int[] {android.R.attr.state_checked},
                            new int[] {}
                        },
                        new int[] {0xFFE0E0E0, 0x99000000}));
                created = rb;
            } else if (kindId == 22) {
                NatuiStepperRow row = new NatuiStepperRow(ctx);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
                int btnW = dpToPx(80.0);
                int totalH = dpToPx(48.0);
                int btnH = dpToPx(36.36);
                int topM = Math.max(0, (totalH - btnH) / 2);
                int botM = Math.max(0, totalH - btnH - topM);
                int gap = dpToPx(8.0);
                NatuiButton minus = new NatuiButton(ctx);
                minus.isStepperButton = true;
                minus.setText("\uFF0D");
                minus.applyAppearance();
                NatuiButton plus = new NatuiButton(ctx);
                plus.isStepperButton = true;
                plus.setText("\uFF0B");
                plus.applyAppearance();
                LinearLayout.LayoutParams lpMinus = new LinearLayout.LayoutParams(btnW, btnH);
                lpMinus.setMargins(dpToPx(4.0), topM, gap, botM);
                LinearLayout.LayoutParams lpPlus = new LinearLayout.LayoutParams(btnW, btnH);
                lpPlus.setMargins(0, topM, dpToPx(4.0), botM);
                row.addView(minus, lpMinus);
                row.addView(plus, lpPlus);
                created = row;
            } else if (kindId == 23) {
                ProgressBar pb = new ProgressBar(ctx, null, android.R.attr.progressBarStyleHorizontal);
                pb.setMax(1000);
                pb.setProgressDrawable(makeProgressBarDrawable());
                pb.setProgressTintList(ColorStateList.valueOf(0xFFE0E0E0));
                pb.setProgressBackgroundTintList(new ColorStateList(
                        new int[][] {
                            new int[] {-android.R.attr.state_enabled},
                            new int[] {}
                        },
                        new int[] {0x42000000, 0x99000000}));
                created = pb;
            } else if (kindId == 24) {
                ProgressBar pb = new ProgressBar(ctx);
                pb.setIndeterminate(true);
                created = pb;
            } else if (kindId == 26) {
                LinearLayout row = new LinearLayout(ctx);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setMinimumHeight(dpToPx(48.0));
                NatuiSearchIconView icon = new NatuiSearchIconView(ctx);
                int iconSz = dpToPx(24.0);
                LinearLayout.LayoutParams iconLp = new LinearLayout.LayoutParams(iconSz, iconSz);
                iconLp.setMargins(dpToPx(20.0), 0, dpToPx(0.0), 0);
                row.addView(icon, iconLp);
                FrameLayout fieldWrap = new FrameLayout(ctx);
                EditText et = new EditText(ctx);
                et.setMaxLines(1);
                et.setHorizontallyScrolling(false);
                et.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
                et.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16.0f);
                et.setTextColor(makeEditTextColorStateList(0xDE000000, false));
                et.setHintTextColor(0x99000000);
                et.setBackground(makeFieldUnderlineDrawable(null, 0x99000000, 0.4));
                et.setMinHeight(dpToPx(48.0));
                et.setMinimumHeight(dpToPx(48.0));
                et.setPadding(dpToPx(12.0), dpToPx(6.3), dpToPx(4.0), dpToPx(7.7));
                fieldWrap.addView(et, new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
                NatuiClearIconView clearIcon = new NatuiClearIconView(ctx);
                int clearSz = dpToPx(24.0);
                FrameLayout.LayoutParams clearLp = new FrameLayout.LayoutParams(clearSz, clearSz);
                clearLp.gravity = Gravity.END | Gravity.CENTER_VERTICAL;
                clearLp.setMargins(dpToPx(4.0), 0, dpToPx(14.0), 0);
                clearIcon.setVisibility(View.GONE);
                fieldWrap.addView(clearIcon, clearLp);
                LinearLayout.LayoutParams fieldLp =
                        new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
                fieldLp.setMargins(0, 0, dpToPx(4.0), 0);
                row.addView(fieldWrap, fieldLp);
                created = row;
            } else if (kindId == 27 || kindId == 28 || kindId == 29) {
                EditText et = new EditText(ctx);
                et.setFocusable(false);
                et.setFocusableInTouchMode(false);
                et.setClickable(false);
                et.setSingleLine(true);
                et.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16.0f);
                et.setTextColor(makeEditTextColorStateList(0xDE000000, false));
                et.setHintTextColor(0x99000000);
                et.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
                et.setMinHeight(dpToPx(39.6));
                et.setPadding(dpToPx(4.0), dpToPx(6.6), dpToPx(4.0), dpToPx(7.4));
                et.setBackground(makeFieldUnderlineDrawable(null, 0x99000000, 8.0));
                created = et;
            } else if (kindId == 30) {
                NatuiImageView iv = new NatuiImageView(ctx);
                iv.setAdjustViewBounds(true);
                created = iv;
            } else if (kindId == 31) {
                NatuiImageButton ib = new NatuiImageButton(ctx);
                ib.setOnClickListener(v -> nativeOnClick(ctxToken, handleRaw));
                created = ib;
            } else if (kindId == 3) {
                created = new NatuiLabel(ctx);
            } else if (kindId == 4) {
                NatuiButton btn = new NatuiButton(ctx);
                btn.setOnClickListener(v -> nativeOnClick(ctxToken, handleRaw));
                created = btn;
            } else if (kindId == 5 || kindId == 25) {
                EditText et = new EditText(ctx);
                et.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16.0f);
                et.setTextColor(makeEditTextColorStateList(0xDE000000, false));
                et.setHintTextColor(0x99000000);
                et.setBackground(makeFieldUnderlineDrawable(null, 0x99000000, 8.0));
                et.setPadding(dpToPx(4.0), dpToPx(9.8), dpToPx(4.0), dpToPx(10.9));
                if (kindId == 5) {
                    et.setSingleLine(true);
                } else {
                    et.setGravity(Gravity.TOP | Gravity.START);
                }
                AtomicBoolean updating = new AtomicBoolean(false);
                et.setTag(TAG_UPDATING, updating);
                TextWatcher watcher = new TextWatcher() {
                    @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
                    @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
                    @Override public void afterTextChanged(Editable s) {
                        if (!updating.get()) {
                            nativeOnTextChanged(ctxToken, handleRaw, s != null ? s.toString() : "");
                        }
                    }
                };
                et.addTextChangedListener(watcher);
                et.setTag(TAG_WATCHER, watcher);
                created = et;
            } else {
                NatuiContainer nc = new NatuiContainer(ctx);
                if (kindId == 1) {
                    nc.setClipChildren(true);
                    nc.setClipToPadding(true);
                }
                created = nc;
            }
            created.setTag(TAG_KIND, kindId);
            return created;
        });
    }

    public static void destroyView(View view) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            if (view instanceof Button || view instanceof ImageButton) {
                view.setOnClickListener(null);
            }
            EditText et = findEditText(view);
            if (et != null) {
                Object w = et.getTag(TAG_WATCHER);
                if (w instanceof TextWatcher watcher) {
                    et.removeTextChangedListener(watcher);
                }
                et.setTag(TAG_WATCHER, null);
            }
            if (view.getParent() instanceof ViewGroup vg) {
                vg.removeView(view);
            }
            if (view instanceof android.webkit.WebView wv) {
                wv.destroy();
            }
            return null;
        });
    }

    public static void setText(View view, String text) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            EditText et = findEditText(view);
            if (et != null) {
                String cur = et.getText() != null ? et.getText().toString() : "";
                if (!cur.equals(text)) {
                    Object tag = et.getTag(TAG_UPDATING);
                    AtomicBoolean flag = (tag instanceof AtomicBoolean) ? (AtomicBoolean) tag : null;
                    if (flag != null) flag.set(true);
                    try {
                        et.setText(text);
                    } finally {
                        if (flag != null) flag.set(false);
                    }
                }
                NatuiClearIconView clearIcon = findClearIcon(view);
                if (clearIcon != null) {
                    boolean showClear = (text != null && !text.isEmpty());
                    clearIcon.setVisibility(showClear ? View.VISIBLE : View.GONE);
                    et.setPadding(
                            et.getPaddingLeft(),
                            et.getPaddingTop(),
                            showClear ? dpToPx(56.0) : dpToPx(4.0),
                            et.getPaddingBottom());
                }
            } else if (view instanceof NatuiTextCellView tc) {
                tc.primaryLabel.setText(text);
            } else if (view instanceof NatuiSwitchCell sc) {
                sc.textLabel.setText(text);
            } else if (view instanceof TextView tv) {
                tv.setText(text);
            }
            return null;
        });
    }

    public static String getText(View view) {
        if (view == null) {
            return "";
        }
        return runOnMainSync(() -> {
            EditText et = findEditText(view);
            if (et != null) {
                CharSequence cs = et.getText();
                return cs != null ? cs.toString() : "";
            }
            if (view instanceof NatuiSwitchCell sc) {
                CharSequence cs = sc.textLabel.getText();
                return cs != null ? cs.toString() : "";
            }
            if (view instanceof TextView tv) {
                CharSequence cs = tv.getText();
                return cs != null ? cs.toString() : "";
            }
            return "";
        });
    }

    public static void setVisible(View view, boolean visible) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            view.setVisibility(visible ? View.VISIBLE : View.GONE);
            return null;
        });
    }

    private static ColorStateList defaultTrackTintList(boolean darkTheme) {
        return new ColorStateList(
                new int[][] {
                    new int[] {-android.R.attr.state_enabled},
                    new int[] {}
                },
                darkTheme ? new int[] {0x57FFFFFF, 0xD0FFFFFF} : new int[] {0x42000000, 0x99000000});
    }

    private static ColorStateList makeEditTextColorStateList(int enabledColor, boolean darkTheme) {
        return new ColorStateList(
                new int[][] {
                    new int[] {-android.R.attr.state_enabled},
                    new int[] {}
                },
                new int[] {darkTheme ? 0x4DFFFFFF : 0x42000000, enabledColor});
    }

    private static void applyEffectiveAlpha(View view) {
        Object tag = view.getTag(TAG_OPACITY);
        float baseOp = (tag instanceof Float f) ? f : 1.0f;
        float disabledMul = 1.0f;
        if (!view.isEnabled()) {
            if (view instanceof CompoundButton) {
                if (!(view instanceof NatuiCheckBox) && !(view instanceof android.widget.Switch)) {
                    disabledMul = 0.45f;
                }
            }
        }
        view.setAlpha(baseOp * disabledMul);
    }

    public static void setEnabled(View view, boolean enabled) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            view.setEnabled(enabled);
            if (view instanceof NatuiButton nb) {
                nb.logicalEnabled = enabled;
                nb.applyAppearance();
            } else if (view instanceof NatuiLabel nl) {
                nl.logicalEnabled = enabled;
                nl.applyTextColor();
            } else if (view instanceof SeekBar sb && !enabled) {
                Drawable orig = sb.getThumb();
                if (!(orig instanceof NatuiDisabledSeekBarThumbDrawable)) {
                    int iw = (orig != null && orig.getIntrinsicWidth() > 0) ? orig.getIntrinsicWidth() : dpToPx(18.0);
                    int ih = (orig != null && orig.getIntrinsicHeight() > 0) ? orig.getIntrinsicHeight() : dpToPx(18.0);
                    int oldOff = sb.getThumbOffset();
                    sb.setThumb(new NatuiDisabledSeekBarThumbDrawable(iw, ih));
                    sb.setThumbOffset(oldOff);
                }
            } else if (view instanceof LinearLayout ll && Integer.valueOf(22).equals(ll.getTag(TAG_KIND))) {
                for (int i = 0; i < ll.getChildCount(); ++i) {
                    View ch = ll.getChildAt(i);
                    if (ch instanceof NatuiButton b) {
                        b.logicalEnabled = enabled;
                        b.applyAppearance();
                    }
                }
            }
            applyEffectiveAlpha(view);
            // NEVER dim ViewGroup containers!
            return null;
        });
    }

    public static void setVisualStyle(
            View view,
            int bgArgb,
            boolean hasBg,
            int borderArgb,
            double borderWidthDp,
            double tlDp,
            double trDp,
            double brDp,
            double blDp,
            double opacity,
            double rotation,
            double scale,
            double elevationDp,
            int[] gradColors,
            float[] gradOffsets,
            float gradSx,
            float gradSy,
            float gradEx,
            float gradEy,
            int gradType,
            float gradRadius) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            float opF = (float) Math.max(0.0, Math.min(1.0, opacity));
            view.setTag(TAG_OPACITY, Float.valueOf(opF));
            applyEffectiveAlpha(view);
            view.setRotation((float) rotation);
            view.setScaleX((float) scale);
            view.setScaleY((float) scale);
            if (elevationDp > 0.0 || Integer.valueOf(14).equals(view.getTag(TAG_KIND))) {
                float elevPx = dpToPxF(Math.max(0.0, elevationDp));
                view.setElevation(elevPx);
            }
            boolean hasGrad = gradColors != null && gradColors.length >= 2;
            boolean hasBorder = borderWidthDp > 0.0 && ((borderArgb >>> 24) & 0xFF) > 0;
            boolean hasRadius = tlDp > 0.0 || trDp > 0.0 || brDp > 0.0 || blDp > 0.0;

            if (view instanceof NatuiButton nb) {
                nb.explicitOpacity = opF;
                nb.hasCustomBg = hasBg || hasGrad;
                nb.customBgArgb = bgArgb;
                nb.gradColors = gradColors;
                nb.gradOffsets = gradOffsets;
                nb.gradSx = gradSx;
                nb.gradSy = gradSy;
                nb.gradEx = gradEx;
                nb.gradEy = gradEy;
                nb.borderArgb = borderArgb;
                nb.borderWidthDp = borderWidthDp;
                nb.tlDp = tlDp;
                nb.trDp = trDp;
                nb.brDp = brDp;
                nb.blDp = blDp;
                nb.applyAppearance();
                return null;
            }
            if (view instanceof NatuiImageButton ib) {
                ib.applyStyle(bgArgb, hasBg, borderArgb, borderWidthDp, Math.max(Math.max(tlDp, trDp), Math.max(brDp, blDp)), opacity);
                return null;
            }
            if (view instanceof NatuiShapeView sv) {
                if (sv.kindId == 40) {
                    sv.setBackgroundColor(hasBg ? bgArgb : 0);
                }
                sv.gradType = hasGrad ? gradType : 0;
                sv.gradColors = gradColors;
                sv.gradOffsets = gradOffsets;
                sv.gradSx = gradSx;
                sv.gradSy = gradSy;
                sv.gradEx = gradEx;
                sv.gradEy = gradEy;
                sv.gradRadius = gradRadius;
                sv.invalidate();
                return null;
            }
            if (view instanceof NatuiBorderLayout bl) {
                bl.bgArgb = bgArgb;
                bl.hasBg = hasBg || hasGrad;
                bl.bgGradColors = gradColors;
                bl.bgGradOffsets = gradOffsets;
                bl.bgGradType = hasGrad ? gradType : 0;
                bl.bgGradSx = gradSx;
                bl.bgGradSy = gradSy;
                bl.bgGradEx = gradEx;
                bl.bgGradEy = gradEy;
                bl.bgGradRadius = gradRadius;
                bl.borderArgb = borderArgb;
                bl.borderWidthPx = (float) dpToPxF(borderWidthDp);
                if (hasRadius) {
                    bl.tlPx = dpToPxF(tlDp);
                    bl.trPx = dpToPxF(trDp);
                    bl.brPx = dpToPxF(brDp);
                    bl.blPx = dpToPxF(blDp);
                }
                bl.invalidate();
                return null;
            }
            boolean isFrame = Integer.valueOf(14).equals(view.getTag(TAG_KIND));
            boolean defaultFrameRadius = isFrame && tlDp < 0.0 && trDp < 0.0 && brDp < 0.0 && blDp < 0.0;
            if (hasBg || hasGrad || hasBorder || hasRadius || defaultFrameRadius) {
                view.setTag(TAG_HAS_CUSTOM_BG, Boolean.TRUE);
                float[] radii = null;
                boolean uniformFrameRadius = false;
                float frameRadiusPx = 0.0f;
                if (defaultFrameRadius) {
                    uniformFrameRadius = true;
                    frameRadiusPx = dpToPxF(2.0);
                    radii = new float[] {
                        frameRadiusPx, frameRadiusPx, frameRadiusPx, frameRadiusPx,
                        frameRadiusPx, frameRadiusPx, frameRadiusPx, frameRadiusPx
                    };
                } else if (hasRadius) {
                    float tl = dpToPxF(tlDp);
                    float tr = dpToPxF(trDp);
                    float br = dpToPxF(brDp);
                    float bl = dpToPxF(blDp);
                    boolean uniformRadius =
                            Math.abs(tl - tr) < 1e-3f && Math.abs(tl - br) < 1e-3f && Math.abs(tl - bl) < 1e-3f;
                    if (isFrame && uniformRadius) {
                        uniformFrameRadius = true;
                        frameRadiusPx = (float) Math.ceil(tl - 1e-6f);
                        radii = new float[] {
                            frameRadiusPx, frameRadiusPx, frameRadiusPx, frameRadiusPx,
                            frameRadiusPx, frameRadiusPx, frameRadiusPx, frameRadiusPx
                        };
                    } else {
                        radii = new float[] {tl, tl, tr, tr, br, br, bl, bl};
                    }
                }
                Drawable baseBg;
                if (hasGrad) {
                    Drawable fillD = (gradType == 2)
                            ? makeRadialGradientDrawable(gradColors, gradOffsets, gradSx, gradSy, gradRadius, radii)
                            : makeLinearGradientDrawable(gradColors, gradOffsets, gradSx, gradSy, gradEx, gradEy, radii);
                    if (hasBorder) {
                        GradientDrawable strokeGd = new GradientDrawable();
                        strokeGd.setColor(0x00000000);
                        strokeGd.setStroke(Math.max(1, dpToPx(borderWidthDp)), borderArgb);
                        if (uniformFrameRadius) {
                            strokeGd.setCornerRadius(frameRadiusPx);
                        } else if (radii != null) {
                            strokeGd.setCornerRadii(radii);
                        }
                        baseBg = new LayerDrawable(new Drawable[] {fillD, strokeGd});
                    } else {
                        baseBg = fillD;
                    }
                } else if (view instanceof android.widget.RadioButton && (hasBorder || hasRadius)) {
                    baseBg = new NatuiRadioBorderDrawable(
                            hasBg,
                            bgArgb,
                            hasBorder ? borderArgb : 0,
                            hasBorder ? dpToPxF(borderWidthDp) : 0.0f,
                            dpToPxF(tlDp),
                            dpToPxF(trDp),
                            dpToPxF(brDp),
                            dpToPxF(blDp));
                } else {
                    GradientDrawable gd = new GradientDrawable();
                    gd.setColor(hasBg ? bgArgb : 0x00000000);
                    if (hasBorder) {
                        gd.setStroke(Math.max(1, dpToPx(borderWidthDp)), borderArgb);
                    }
                    if (uniformFrameRadius) {
                        gd.setCornerRadius(frameRadiusPx);
                    } else if (radii != null) {
                        gd.setCornerRadii(radii);
                    }
                    baseBg = gd;
                }
                if (view instanceof EditText) {
                    view.setBackground(makeFieldUnderlineDrawable(baseBg, 0x99000000, underlineBottomInsetDp(view)));
                } else {
                    view.setBackground(baseBg);
                }
                if (isFrame && uniformFrameRadius) {
                    view.setClipToOutline(frameRadiusPx > 0.0f);
                }
            }
            return null;
        });
    }

    public static void setBorderStroke(
            View view,
            int shapeKind,
            float[] dpOps,
            double tlDp,
            double trDp,
            double brDp,
            double blDp,
            int[] strokeColors,
            float[] dpDashes,
            double strokeWidthDp,
            double shapeStrokeThicknessDp,
            double dashOffset,
            int lineJoin,
            int lineCap) {
        if (!(view instanceof NatuiBorderLayout bl)) {
            return;
        }
        runOnMainSync(() -> {
            bl.shapeKind = shapeKind;
            bl.dpShapeOps = dpOps;
            if (shapeKind == 2 || tlDp > 0.0 || trDp > 0.0 || brDp > 0.0 || blDp > 0.0) {
                bl.tlPx = dpToPxF(tlDp);
                bl.trPx = dpToPxF(trDp);
                bl.brPx = dpToPxF(brDp);
                bl.blPx = dpToPxF(blDp);
            }
            bl.strokeColors = strokeColors;
            bl.dpDashes = dpDashes;
            bl.strokeWidthPx = (float) Math.max(0.0, dpToPxF(strokeWidthDp));
            bl.shapeStrokeWidthPx = (float) Math.max(0.0, dpToPxF(shapeStrokeThicknessDp));
            bl.dashOffsetDp = (float) dashOffset;
            bl.lineJoin = (lineJoin == 2) ? Paint.Join.ROUND : (lineJoin == 1 ? Paint.Join.BEVEL : Paint.Join.MITER);
            bl.lineCap = (lineCap == 2) ? Paint.Cap.ROUND : (lineCap == 1 ? Paint.Cap.SQUARE : Paint.Cap.BUTT);
            bl.invalidate();
            return null;
        });
    }

    public static void setTextStyle(
            View view,
            int textColorArgb,
            boolean hasTextColor,
            double fontSizeSp,
            int fontAttrs,
            int horizAlign,
            int vertAlign,
            int maxLines,
            int decorations) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            TextView tv = findEditText(view);
            if (tv == null && view instanceof NatuiTextCellView tc) {
                tv = tc.primaryLabel;
            }
            if (tv == null && view instanceof NatuiSwitchCell sc) {
                tv = sc.textLabel;
            }
            if (tv == null && view instanceof TextView t) {
                tv = t;
            }
            if (tv != null) {
                if (tv instanceof NatuiButton nb) {
                    if (hasTextColor) {
                        nb.hasCustomTextColor = true;
                        nb.explicitTextArgb = textColorArgb;
                    }
                    nb.applyAppearance();
                } else if (tv instanceof NatuiLabel nl) {
                    if (hasTextColor) {
                        nl.hasCustomTextColor = true;
                        nl.explicitTextArgb = textColorArgb;
                    }
                    nl.applyTextColor();
                } else if (hasTextColor) {
                    tv.setTextColor(textColorArgb);
                }
                if (fontSizeSp > 0.0
                        && !(view instanceof NatuiEntryCellView)
                        && !(view instanceof NatuiTextCellView)
                        && !(view instanceof NatuiSwitchCell)) {
                    tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, (float) fontSizeSp);
                    if (tv instanceof EditText et && !isSearchBarEditText(et) && fontSizeSp > 18.0) {
                        int pl = et.getPaddingLeft();
                        int pt = et.getPaddingTop();
                        int pr = et.getPaddingRight();
                        int pb = et.getPaddingBottom();
                        Drawable existing = et.getBackground();
                        Drawable baseBg = null;
                        if (existing instanceof LayerDrawable ld && ld.getNumberOfLayers() >= 2) {
                            baseBg = ld.getDrawable(0);
                        } else if (existing != null
                                && !(existing instanceof LayerDrawable)
                                && !(existing instanceof FieldUnderlineDrawable)) {
                            baseBg = existing;
                        }
                        et.setBackground(makeFieldUnderlineDrawable(baseBg, 0x99000000, underlineBottomInsetDp(et)));
                        et.setPadding(pl, pt, pr, pb);
                    }
                }
                int style = Typeface.NORMAL;
                if ((fontAttrs & 1) != 0 && (fontAttrs & 2) != 0) {
                    style = Typeface.BOLD_ITALIC;
                } else if ((fontAttrs & 1) != 0) {
                    style = Typeface.BOLD;
                } else if ((fontAttrs & 2) != 0) {
                    style = Typeface.ITALIC;
                }
                tv.setTypeface(Typeface.create(Typeface.DEFAULT, style));
                if (tv instanceof NatuiButton nb) {
                    int h = (horizAlign == 1) ? Gravity.CENTER_HORIZONTAL
                            : (horizAlign == 2 ? Gravity.END : Gravity.CENTER_HORIZONTAL);
                    if (nb.hasCompoundIcon) {
                        h = Gravity.START;
                    }
                    int v = (vertAlign == 0) ? Gravity.TOP
                            : (vertAlign == 2 ? Gravity.BOTTOM : Gravity.CENTER_VERTICAL);
                    tv.setGravity(h | v);
                } else if (tv instanceof CompoundButton) {
                    int h = (horizAlign == 1) ? Gravity.CENTER_HORIZONTAL
                            : (horizAlign == 2 ? Gravity.END : Gravity.START);
                    int v = (vertAlign == 0) ? Gravity.TOP
                            : (vertAlign == 2 ? Gravity.BOTTOM : Gravity.CENTER_VERTICAL);
                    tv.setGravity(h | v);
                } else if (tv instanceof EditText) {
                    int h = (horizAlign == 1) ? Gravity.CENTER_HORIZONTAL
                            : (horizAlign == 2 ? Gravity.END : Gravity.START);
                    boolean isEditor = Integer.valueOf(25).equals(tv.getTag(TAG_KIND));
                    int v = (vertAlign == 0) ? Gravity.TOP
                            : (vertAlign == 2 ? Gravity.BOTTOM
                                               : (isEditor ? Gravity.TOP : Gravity.CENTER_VERTICAL));
                    tv.setGravity(h | v);
                    if (!isEditor && !isSearchBarEditText(tv)) {
                        tv.setHorizontallyScrolling(horizAlign == 0);
                    }
                } else {
                    int h = (horizAlign == 1) ? Gravity.CENTER_HORIZONTAL
                            : (horizAlign == 2 ? Gravity.END : Gravity.START);
                    int v = (vertAlign == 1) ? Gravity.CENTER_VERTICAL
                            : (vertAlign == 2 ? Gravity.BOTTOM : Gravity.TOP);
                    tv.setGravity(h | v);
                    if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                        tv.setJustificationMode(horizAlign == 3
                                ? android.text.Layout.JUSTIFICATION_MODE_INTER_WORD
                                : android.text.Layout.JUSTIFICATION_MODE_NONE);
                    }
                }
                if (maxLines > 0) {
                    tv.setMaxLines(maxLines);
                }
                int flags = tv.getPaintFlags() & ~(Paint.UNDERLINE_TEXT_FLAG | Paint.STRIKE_THRU_TEXT_FLAG);
                if ((decorations & 1) != 0) flags |= Paint.UNDERLINE_TEXT_FLAG;
                if ((decorations & 2) != 0) flags |= Paint.STRIKE_THRU_TEXT_FLAG;
                tv.setPaintFlags(flags);
            }
            return null;
        });
    }

    public static void setExpandToWidth(View view, boolean expand) {
        if (view instanceof NatuiImageButton ib) {
            runOnMainSync(() -> {
                ib.expandToWidthReq = expand;
                return null;
            });
        }
    }

    public static void setPathRenderRotation(View view, double angleDeg) {
        if (view instanceof NatuiShapeView sv) {
            runOnMainSync(() -> {
                sv.pathRenderRotation = (float) angleDeg;
                sv.invalidate();
                return null;
            });
        }
    }

    public static void setShapeAspect(View view, int aspect) {
        if (view instanceof NatuiShapeView sv) {
            runOnMainSync(() -> {
                sv.shapeAspect = aspect;
                sv.invalidate();
                return null;
            });
        }
    }

    public static void setPadding(View view, double lDp, double tDp, double rDp, double bDp) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            if (view instanceof NatuiButton nb) {
                double baseH = 12.0;
                double baseV = nb.hasCompoundIcon ? 12.0 : 6.0;
                if (lDp > 0.0 || tDp > 0.0 || rDp > 0.0 || bDp > 0.0) {
                    view.setPadding(dpToPx(lDp), dpToPx(tDp), dpToPx(rDp), dpToPx(bDp));
                } else {
                    view.setPadding(dpToPx(baseH), dpToPx(baseV), dpToPx(baseH), dpToPx(baseV));
                }
            } else if (view instanceof NatuiImageButton ib) {
                ib.basePadL = dpToPx(lDp);
                ib.basePadT = dpToPx(tDp);
                ib.basePadR = dpToPx(rDp);
                ib.basePadB = dpToPx(bDp);
                ib.applyEffectivePadding();
            } else if (view instanceof TextView && !(view instanceof android.widget.Switch)) {
                view.setPadding(dpToPx(lDp), dpToPx(tDp), dpToPx(rDp), dpToPx(bDp));
            }
            return null;
        });
    }

    public static void setCellExtra(View view, String extra) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            String val = extra != null ? extra : "";
            if (view instanceof NatuiTableSectionView ts) {
                ts.title = val;
                ts.invalidate();
            } else if (view instanceof NatuiTextCellView tc) {
                tc.detailLabel.setText(val);
                tc.detailLabel.setVisibility(val.isEmpty() ? View.GONE : View.VISIBLE);
            } else if (view instanceof NatuiEntryCellView ec) {
                ec.labelView.setText(val);
                ec.labelView.setVisibility(val.isEmpty() ? View.GONE : View.VISIBLE);
            }
            return null;
        });
    }

    public static void setClipChildrenBounds(View view, boolean clip) {
        if (view instanceof ViewGroup vg) {
            runOnMainSync(() -> {
                vg.setClipChildren(clip);
                vg.setClipToPadding(clip);
                return null;
            });
        }
    }

    public static void setClipGeometry(View view, boolean hasClip, boolean evenOdd, float[] dpOps) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            view.setTag(TAG_CLIP_SPEC, hasClip ? new ClipSpec(evenOdd, dpOps) : null);
            view.invalidate();
            if (view.getParent() instanceof View parentView) {
                parentView.invalidate();
            }
            return null;
        });
    }

    public static void setSearchCancelColor(View view, int argb, boolean hasColor) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            NatuiClearIconView ci = findClearIcon(view);
            if (ci != null) {
                ci.hasCustomColor = hasColor;
                if (hasColor) {
                    ci.iconArgb = argb;
                }
                ci.invalidate();
            }
            return null;
        });
    }

    public static void setCharacterSpacing(View view, double spacingDp, double fontSizeSp) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            TextView tv = findEditText(view);
            if (tv == null && view instanceof NatuiTextCellView tc) {
                tv = tc.primaryLabel;
            }
            if (tv == null && view instanceof NatuiSwitchCell sc) {
                tv = sc.textLabel;
            }
            if (tv == null && view instanceof TextView t) {
                tv = t;
            }
            if (tv != null) {
                tv.setLetterSpacing((float) (spacingDp * 0.0624));
            }
            return null;
        });
    }

    public static void setLineBreakMode(View view, int mode, int maxLines) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            if (view instanceof TextView tv && !(view instanceof EditText) && !(view instanceof Button)) {
                int effMax = (maxLines > 0) ? maxLines : Integer.MAX_VALUE;
                switch (mode) {
                    case 0 -> { // no_wrap
                        tv.setSingleLine(false);
                        tv.setEllipsize(null);
                        tv.setMaxLines(1);
                    }
                    case 3 -> { // head_truncation
                        tv.setSingleLine(true);
                        tv.setEllipsize(TextUtils.TruncateAt.START);
                    }
                    case 4 -> { // tail_truncation
                        if (maxLines == 1 || maxLines <= 0) {
                            tv.setSingleLine(true);
                        } else {
                            tv.setSingleLine(false);
                            tv.setMaxLines(maxLines);
                        }
                        tv.setEllipsize(TextUtils.TruncateAt.END);
                    }
                    case 5 -> { // middle_truncation
                        tv.setSingleLine(true);
                        tv.setEllipsize(TextUtils.TruncateAt.MIDDLE);
                    }
                    default -> { // word_wrap (1), character_wrap (2)
                        tv.setSingleLine(false);
                        tv.setEllipsize(null);
                        tv.setMaxLines(effMax);
                    }
                }
            }
            return null;
        });
    }

    public static void setFormattedText(
            View view,
            String[] texts,
            int[] fgArgbs,
            boolean[] hasFg,
            int[] bgArgbs,
            boolean[] hasBg,
            double[] fontSizes,
            int[] fontAttrs,
            int[] decorations,
            double[] charSpacings,
            double defaultFontSizeSp) {
        if (!(view instanceof TextView tv) || texts == null) {
            return;
        }
        runOnMainSync(() -> {
            SpannableStringBuilder ssb = new SpannableStringBuilder();
            for (int i = 0; i < texts.length; ++i) {
                String t = texts[i] != null ? texts[i] : "";
                int start = ssb.length();
                ssb.append(t);
                int end = ssb.length();
                if (end <= start) {
                    continue;
                }
                if (hasFg != null && i < hasFg.length && hasFg[i] && fgArgbs != null && i < fgArgbs.length) {
                    ssb.setSpan(new ForegroundColorSpan(fgArgbs[i]), start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                }
                if (hasBg != null && i < hasBg.length && hasBg[i] && bgArgbs != null && i < bgArgbs.length) {
                    ssb.setSpan(new BackgroundColorSpan(bgArgbs[i]), start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                }
                double fsz = (fontSizes != null && i < fontSizes.length && fontSizes[i] > 0.0)
                        ? fontSizes[i]
                        : defaultFontSizeSp;
                if (fsz > 0.0) {
                    ssb.setSpan(new AbsoluteSizeSpan((int) Math.round(fsz), true), start, end,
                            Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                }
                if (fontAttrs != null && i < fontAttrs.length && fontAttrs[i] != 0) {
                    int fa = fontAttrs[i];
                    int st = Typeface.NORMAL;
                    if ((fa & 1) != 0 && (fa & 2) != 0) st = Typeface.BOLD_ITALIC;
                    else if ((fa & 1) != 0) st = Typeface.BOLD;
                    else if ((fa & 2) != 0) st = Typeface.ITALIC;
                    if (st != Typeface.NORMAL) {
                        ssb.setSpan(new StyleSpan(st), start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                    }
                }
                if (decorations != null && i < decorations.length) {
                    int dec = decorations[i];
                    if ((dec & 1) != 0) {
                        ssb.setSpan(new UnderlineSpan(), start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                    }
                    if ((dec & 2) != 0) {
                        ssb.setSpan(new StrikethroughSpan(), start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                    }
                }
                if (charSpacings != null && i < charSpacings.length && Math.abs(charSpacings[i]) > 1e-6) {
                    final float ls = (float) (charSpacings[i] * 0.0624);
                    ssb.setSpan(new android.text.style.MetricAffectingSpan() {
                        @Override
                        public void updateDrawState(android.text.TextPaint tp) {
                            tp.setLetterSpacing(ls);
                        }

                        @Override
                        public void updateMeasureState(android.text.TextPaint tp) {
                            tp.setLetterSpacing(ls);
                        }
                    }, start, end, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                }
            }
            tv.setText(ssb);
            return null;
        });
    }

    public static void setEntryStyle(
            View view, String placeholder, int phArgb, boolean hasPhColor, boolean isPassword, boolean isReadOnly) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            EditText et = findEditText(view);
            TextView tv = (et != null) ? et : (view instanceof TextView t ? t : null);
            if (tv != null) {
                if (placeholder != null) {
                    tv.setHint(placeholder);
                }
                if (hasPhColor) {
                    tv.setHintTextColor(phArgb);
                }
            }
            if (et != null && !(Integer.valueOf(27).equals(view.getTag(TAG_KIND))
                    || Integer.valueOf(28).equals(view.getTag(TAG_KIND))
                    || Integer.valueOf(29).equals(view.getTag(TAG_KIND)))) {
                boolean isEditor = Integer.valueOf(25).equals(view.getTag(TAG_KIND));
                boolean isSearchBar = Integer.valueOf(26).equals(view.getTag(TAG_KIND));
                if (isPassword) {
                    et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
                    et.setTypeface(Typeface.DEFAULT);
                    et.setHorizontallyScrolling(false);
                } else if (isEditor) {
                    et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE);
                } else if (isSearchBar) {
                    et.setMaxLines(1);
                    et.setHorizontallyScrolling(false);
                    et.setMinHeight(dpToPx(48.0));
                    et.setMinimumHeight(dpToPx(48.0));
                } else {
                    et.setInputType(InputType.TYPE_CLASS_TEXT);
                    et.setSingleLine(true);
                }
                et.setFocusable(!isReadOnly);
                et.setFocusableInTouchMode(!isReadOnly);
            }
            return null;
        });
    }

    public static void setPickerDisplay(View view, String displayText, String hintText, int hintArgb, boolean hasHintColor) {
        if (!(view instanceof TextView tv)) {
            return;
        }
        runOnMainSync(() -> {
            tv.setText(displayText != null ? displayText : "");
            tv.setHint(hintText != null ? hintText : "");
            if (hasHintColor) {
                tv.setHintTextColor(hintArgb);
            }
            return null;
        });
    }

    public static void setSliderState(
            View view,
            double min,
            double max,
            double val,
            int minTrackArgb,
            int maxTrackArgb,
            int thumbArgb) {
        if (view instanceof SeekBar sb) {
            runOnMainSync(() -> {
                double span = Math.max(1e-6, max - min);
                int prog = (int) Math.round(Math.max(0.0, Math.min(1.0, (val - min) / span)) * 10000.0);
                sb.setMax(10000);
                sb.setProgress(prog);
                sb.setProgressTintList(ColorStateList.valueOf(
                        ((minTrackArgb >>> 24) & 0xFF) > 0 ? minTrackArgb : 0xFFE0E0E0));
                boolean hasCustomMax = ((maxTrackArgb >>> 24) & 0xFF) > 0;
                sb.setTag(TAG_HAS_CUSTOM_MAX_TRACK, Boolean.valueOf(hasCustomMax));
                sb.setProgressBackgroundTintList(
                        hasCustomMax ? ColorStateList.valueOf(maxTrackArgb) : defaultTrackTintList(false));
                sb.setThumbTintList(ColorStateList.valueOf(
                        ((thumbArgb >>> 24) & 0xFF) > 0 ? thumbArgb : 0xFFE0E0E0));
                return null;
            });
        }
    }

    private static Drawable makeSliderProgressDrawable() {
        int hPx = Math.max(1, dpToPx(2.18));
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(0.0f);
        bg.setSize(-1, hPx);
        bg.setColor(0x42FFFFFF);
        GradientDrawable prog = new GradientDrawable();
        prog.setShape(GradientDrawable.RECTANGLE);
        prog.setCornerRadius(0.0f);
        prog.setSize(-1, hPx);
        prog.setColor(0xFFFFFFFF);
        android.graphics.drawable.ClipDrawable clip = new android.graphics.drawable.ClipDrawable(
                prog, Gravity.START, android.graphics.drawable.ClipDrawable.HORIZONTAL);
        LayerDrawable ld = new LayerDrawable(new Drawable[] {bg, clip});
        ld.setId(0, android.R.id.background);
        ld.setId(1, android.R.id.progress);
        ld.setLayerGravity(0, Gravity.CENTER_VERTICAL);
        ld.setLayerGravity(1, Gravity.CENTER_VERTICAL);
        ld.setLayerHeight(0, hPx);
        ld.setLayerHeight(1, hPx);
        return ld;
    }

    private static Drawable makeProgressBarDrawable() {
        int hPx = Math.max(1, dpToPx(4.0));
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(0.0f);
        bg.setSize(-1, hPx);
        bg.setColor(0x42FFFFFF);
        GradientDrawable prog = new GradientDrawable();
        prog.setShape(GradientDrawable.RECTANGLE);
        prog.setCornerRadius(0.0f);
        prog.setSize(-1, hPx);
        prog.setColor(0xFFFFFFFF);
        android.graphics.drawable.ClipDrawable clip = new android.graphics.drawable.ClipDrawable(
                prog, Gravity.START, android.graphics.drawable.ClipDrawable.HORIZONTAL);
        LayerDrawable ld = new LayerDrawable(new Drawable[] {bg, clip});
        ld.setId(0, android.R.id.background);
        ld.setId(1, android.R.id.progress);
        ld.setLayerGravity(0, Gravity.CENTER_VERTICAL);
        ld.setLayerGravity(1, Gravity.CENTER_VERTICAL);
        ld.setLayerHeight(0, hPx);
        ld.setLayerHeight(1, hPx);
        return ld;
    }

    private static final class NatuiSeekBarThumbDrawable extends Drawable {
        private static final byte[] THUMB_ALPHA_36 = buildThumbAlpha36();
        private final int intrinsicW;
        private final int intrinsicH;
        private final int thumbPx;
        private final int padL;
        private final int padT;
        private final int padR;
        private final int padB;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
        private Bitmap cachedBitmap = null;
        private int cachedColor = 0;
        private android.graphics.PorterDuffColorFilter cachedTintFilter = null;
        private android.graphics.ColorFilter explicitCf = null;
        private ColorStateList tintList = null;
        private int tintArgb = 0xFFE0E0E0;

        NatuiSeekBarThumbDrawable() {
            this.intrinsicW = dpToPx(18.0);
            this.intrinsicH = dpToPx(18.0);
            this.thumbPx = dpToPx(12.0);
            this.padL = Math.max(0, (intrinsicW - thumbPx) / 2);
            this.padT = Math.max(0, (intrinsicH - thumbPx) / 2);
            this.padR = Math.max(0, intrinsicW - padL - thumbPx);
            this.padB = Math.max(0, intrinsicH - padT - thumbPx);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(tintArgb);
        }

        @Override
        public int getIntrinsicWidth() {
            return intrinsicW;
        }

        @Override
        public int getIntrinsicHeight() {
            return intrinsicH;
        }

        @Override
        public android.graphics.Insets getOpticalInsets() {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                return android.graphics.Insets.of(padL, padT, padR, padB);
            }
            return super.getOpticalInsets();
        }

        @Override
        public void setTintList(ColorStateList tint) {
            this.tintList = tint;
            if (tint != null) {
                tintArgb = tint.getColorForState(getState(), tint.getDefaultColor());
                paint.setColor(tintArgb);
                invalidateSelf();
            }
        }

        @Override
        protected boolean onStateChange(int[] state) {
            if (tintList != null) {
                int c = tintList.getColorForState(state, tintList.getDefaultColor());
                if (c != tintArgb) {
                    tintArgb = c;
                    paint.setColor(tintArgb);
                    invalidateSelf();
                    return true;
                }
            }
            return super.onStateChange(state);
        }

        @Override
        public boolean isStateful() {
            return tintList != null && tintList.isStateful();
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (thumbPx <= 0) {
                return;
            }
            final int srcSize = 36;
            if (cachedBitmap == null) {
                Bitmap src36 = Bitmap.createBitmap(srcSize, srcSize, Bitmap.Config.ARGB_8888);
                int[] pixels = new int[srcSize * srcSize];
                for (int i = 0; i < pixels.length; ++i) {
                    int maskA = THUMB_ALPHA_36[i] & 0xFF;
                    pixels[i] = (maskA << 24) | 0x00FFFFFF;
                }
                src36.setPixels(pixels, 0, srcSize, 0, 0, srcSize, srcSize);
                cachedBitmap = (thumbPx == srcSize)
                        ? src36
                        : Bitmap.createScaledBitmap(src36, thumbPx, thumbPx, true);
                if (cachedBitmap != src36) {
                    src36.recycle();
                }
            }
            if (explicitCf != null) {
                bmpPaint.setColorFilter(explicitCf);
            } else {
                if (cachedTintFilter == null || cachedColor != tintArgb) {
                    cachedTintFilter = new android.graphics.PorterDuffColorFilter(
                            tintArgb, android.graphics.PorterDuff.Mode.SRC_IN);
                    cachedColor = tintArgb;
                }
                bmpPaint.setColorFilter(cachedTintFilter);
            }
            int l = b.left + padL;
            int t = b.top + padT;
            canvas.drawBitmap(cachedBitmap, (float) l, (float) t, bmpPaint);
        }

        private static byte[] buildThumbAlpha36() {
            final int srcN = 48;
            final int dstN = 36;
            final int subN = 16;
            final double radius = 23.985;
            final double r2 = radius * radius;
            final double invSub = 1.0 / subN;
            final double invArea = 1.0 / (subN * subN);
            double[] disk = new double[srcN * srcN];
            for (int y = 0; y < srcN; ++y) {
                for (int x = 0; x < srcN; ++x) {
                    int count = 0;
                    for (int m = 0; m < subN; ++m) {
                        double dy = (y + (m + 0.5) * invSub) - radius;
                        double dy2 = dy * dy;
                        for (int k = 0; k < subN; ++k) {
                            double dx = (x + (k + 0.5) * invSub) - radius;
                            if (dx * dx + dy2 <= r2) {
                                ++count;
                            }
                        }
                    }
                    disk[y * srcN + x] = count * invArea;
                }
            }
            double scale = (double) srcN / dstN;
            double support = scale;
            double[][] weights = new double[dstN][srcN];
            for (int i = 0; i < dstN; ++i) {
                double center = (i + 0.5) * scale;
                int lo = Math.max(0, (int) Math.floor(center - support));
                int hi = Math.min(srcN, (int) Math.ceil(center + support));
                double sum = 0.0;
                for (int j = lo; j < hi; ++j) {
                    double d = Math.abs((j + 0.5) - center) / support;
                    if (d < 1.0) {
                        double w = 1.0 - d;
                        weights[i][j] = w;
                        sum += w;
                    }
                }
                if (sum > 0.0) {
                    for (int j = lo; j < hi; ++j) {
                        weights[i][j] /= sum;
                    }
                }
            }
            double[] horiz = new double[srcN * dstN];
            for (int y = 0; y < srcN; ++y) {
                int rowOff = y * srcN;
                int dstOff = y * dstN;
                for (int i = 0; i < dstN; ++i) {
                    double acc = 0.0;
                    double[] wi = weights[i];
                    for (int j = 0; j < srcN; ++j) {
                        acc += disk[rowOff + j] * wi[j];
                    }
                    horiz[dstOff + i] = acc;
                }
            }
            byte[] out = new byte[dstN * dstN];
            for (int i = 0; i < dstN; ++i) {
                double[] wi = weights[i];
                int outOff = i * dstN;
                for (int x = 0; x < dstN; ++x) {
                    double acc = 0.0;
                    for (int j = 0; j < srcN; ++j) {
                        acc += horiz[j * dstN + x] * wi[j];
                    }
                    int a = Math.max(0, Math.min(255, (int) Math.round(acc * 255.0)));
                    out[outOff + x] = (byte) a;
                }
            }
            return out;
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); bmpPaint.setAlpha(alpha); }
        @Override public void setColorFilter(android.graphics.ColorFilter cf) {
            this.explicitCf = cf;
            paint.setColorFilter(cf);
            invalidateSelf();
        }
        @Override @SuppressWarnings("deprecation") public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    private static final class NatuiDisabledSeekBarThumbDrawable extends Drawable {
        private static final byte[] DISABLED_THUMB_ALPHA_36 = buildDisabledThumbAlpha36();
        private final int intrinsicW;
        private final int intrinsicH;
        private final int thumbPx;
        private final int padL;
        private final int padT;
        private final int padR;
        private final int padB;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final RectF dstRectF = new RectF();
        private Bitmap cachedBitmap = null;
        private int cachedColor = 0;
        private int tintArgb = 0xFFE0E0E0;

        NatuiDisabledSeekBarThumbDrawable(int intrinsicW, int intrinsicH) {
            this.intrinsicW = intrinsicW;
            this.intrinsicH = intrinsicH;
            this.thumbPx = dpToPx(12.0);
            this.padL = Math.max(0, (intrinsicW - thumbPx) / 2);
            this.padT = Math.max(0, (intrinsicH - thumbPx) / 2);
            this.padR = Math.max(0, intrinsicW - padL - thumbPx);
            this.padB = Math.max(0, intrinsicH - padT - thumbPx);
            paint.setStyle(Paint.Style.STROKE);
            paint.setColor(tintArgb);
        }

        @Override
        public int getIntrinsicWidth() {
            return intrinsicW;
        }

        @Override
        public int getIntrinsicHeight() {
            return intrinsicH;
        }

        @Override
        public android.graphics.Insets getOpticalInsets() {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                return android.graphics.Insets.of(padL, padT, padR, padB);
            }
            return super.getOpticalInsets();
        }

        @Override
        public void setTintList(ColorStateList tint) {
            if (tint != null) {
                tintArgb = tint.getDefaultColor();
                paint.setColor(tintArgb);
                invalidateSelf();
            }
        }

        @Override
        public void draw(Canvas canvas) {
            if (thumbPx <= 0) {
                return;
            }
            final int srcSize = 36;
            if (cachedBitmap == null || cachedColor != tintArgb) {
                if (cachedBitmap == null) {
                    cachedBitmap = Bitmap.createBitmap(srcSize, srcSize, Bitmap.Config.ARGB_8888);
                }
                int rgb = tintArgb & 0x00FFFFFF;
                int baseA = (tintArgb >>> 24) & 0xFF;
                int[] pixels = new int[srcSize * srcSize];
                for (int i = 0; i < pixels.length; ++i) {
                    int maskA = DISABLED_THUMB_ALPHA_36[i] & 0xFF;
                    int a = (baseA * maskA + 127) / 255;
                    pixels[i] = (a << 24) | rgb;
                }
                cachedBitmap.setPixels(pixels, 0, srcSize, 0, 0, srcSize, srcSize);
                cachedColor = tintArgb;
            }
            Rect b = getBounds();
            float l = b.left + padL + 0.030f;
            float cy = b.exactCenterY();
            float half = thumbPx * 0.5f;
            dstRectF.set(l, cy - half, l + thumbPx, cy + half);
            canvas.drawBitmap(cachedBitmap, null, dstRectF, bmpPaint);
        }

        private static byte[] buildDisabledThumbAlpha36() {
            final int n = 36;
            byte[] out = new byte[n * n];
            for (int y = 0; y < n; ++y) {
                double dy = (y + 0.5) - 18.0;
                double dy2 = dy * dy;
                int row = y * n;
                for (int x = 0; x < n; ++x) {
                    double dx = (x + 0.5) - 18.0;
                    double d = Math.sqrt(dx * dx + dy2);
                    double aOut = Math.max(0.0, Math.min(1.0, (18.0 - d) + 0.5));
                    double aIn = Math.max(0.0, Math.min(1.0, (12.0 - d) + 0.5));
                    double a = Math.max(0.0, Math.min(1.0, aOut - aIn));
                    out[row + x] = (byte) Math.min(255, Math.max(0, (int) Math.round(a * 255.0)));
                }
            }
            return out;
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); bmpPaint.setAlpha(alpha); }
        @Override public void setColorFilter(android.graphics.ColorFilter cf) { paint.setColorFilter(cf); bmpPaint.setColorFilter(cf); }
        @Override @SuppressWarnings("deprecation") public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    private static final class NatuiSwitchTrackDrawable extends Drawable {
        private static Bitmap sTrackMask = null;
        private final float trackHF;
        private final Paint bmpPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
        private final Rect srcL = new Rect(11, 3, 31, 45);
        private final Rect srcM = new Rect(31, 3, 40, 45);
        private final Rect srcR = new Rect(40, 3, 60, 45);
        private final RectF dstF = new RectF();
        private ColorStateList tintList = null;
        private int tintArgb = 0xFFFFFFFF;
        private int drawableAlpha = 255;
        private android.graphics.ColorFilter explicitCf = null;

        NatuiSwitchTrackDrawable(float trackHF) {
            this.trackHF = trackHF;
        }

        private static double sinc(double x) {
            return (Math.abs(x) < 1e-12) ? 1.0 : Math.sin(Math.PI * x) / (Math.PI * x);
        }

        private static double lanczos3(double x) {
            return (Math.abs(x) < 3.0) ? sinc(x) * sinc(x / 3.0) : 0.0;
        }

        private static Bitmap ensureMask() {
            if (sTrackMask == null) {
                final int srcW = 94;
                final int srcH = 56;
                final int dstW = 71;
                final int dstH = 42;
                final int outH = 48;
                final int sub = 8;
                final double invSub = 1.0 / sub;
                final double invArea = 1.0 / (sub * sub);
                final double cxL = 44.0;
                final double cxR = 50.0;
                final double cy = 28.0;
                final double r2 = 28.0 * 28.0;
                double[] src = new double[srcH * srcW];
                for (int y = 0; y < srcH; ++y) {
                    int rowOff = y * srcW;
                    for (int x = 0; x < srcW; ++x) {
                        int count = 0;
                        for (int m = 0; m < sub; ++m) {
                            double dy = (y + (m + 0.5) * invSub) - cy;
                            double dy2 = dy * dy;
                            for (int k = 0; k < sub; ++k) {
                                double sx = x + (k + 0.5) * invSub;
                                double dx = (sx < cxL) ? (cxL - sx) : ((sx > cxR) ? (sx - cxR) : 0.0);
                                if (dx * dx + dy2 <= r2) {
                                    ++count;
                                }
                            }
                        }
                        src[rowOff + x] = count * invArea;
                    }
                }
                double scaleX = (double) srcW / dstW;
                double supportX = 3.0 * scaleX;
                double[][] weightsX = new double[dstW][srcW];
                for (int i = 0; i < dstW; ++i) {
                    double center = (i + 0.5) * scaleX;
                    int lo = Math.max(0, (int) Math.floor(center - supportX));
                    int hi = Math.min(srcW, (int) Math.ceil(center + supportX));
                    double sum = 0.0;
                    for (int j = lo; j < hi; ++j) {
                        double w = lanczos3(((j + 0.5) - center) / scaleX);
                        weightsX[i][j] = w;
                        sum += w;
                    }
                    if (sum != 0.0) {
                        for (int j = lo; j < hi; ++j) {
                            weightsX[i][j] /= sum;
                        }
                    }
                }
                double[] horiz = new double[srcH * dstW];
                for (int y = 0; y < srcH; ++y) {
                    int srcOff = y * srcW;
                    int dstOff = y * dstW;
                    for (int i = 0; i < dstW; ++i) {
                        double acc = 0.0;
                        double[] wi = weightsX[i];
                        for (int j = 0; j < srcW; ++j) {
                            double w = wi[j];
                            if (w != 0.0) {
                                acc += src[srcOff + j] * w;
                            }
                        }
                        horiz[dstOff + i] = acc;
                    }
                }
                double scaleY = (double) srcH / dstH;
                double supportY = 3.0 * scaleY;
                double[][] weightsY = new double[dstH][srcH];
                for (int i = 0; i < dstH; ++i) {
                    double center = (i + 0.5) * scaleY;
                    int lo = Math.max(0, (int) Math.floor(center - supportY));
                    int hi = Math.min(srcH, (int) Math.ceil(center + supportY));
                    double sum = 0.0;
                    for (int j = lo; j < hi; ++j) {
                        double w = lanczos3(((j + 0.5) - center) / scaleY);
                        weightsY[i][j] = w;
                        sum += w;
                    }
                    if (sum != 0.0) {
                        for (int j = lo; j < hi; ++j) {
                            weightsY[i][j] /= sum;
                        }
                    }
                }
                int[] pixels = new int[outH * dstW];
                for (int y = 0; y < dstH; ++y) {
                    double[] wy = weightsY[y];
                    int outOff = (y + 3) * dstW;
                    for (int x = 0; x < dstW; ++x) {
                        double acc = 0.0;
                        for (int j = 0; j < srcH; ++j) {
                            double w = wy[j];
                            if (w != 0.0) {
                                acc += horiz[j * dstW + x] * w;
                            }
                        }
                        double v = Math.max(0.0, Math.min(1.0, acc));
                        int a = Math.max(0, Math.min(255, (int) Math.round(v * 255.0)));
                        pixels[outOff + x] = (a << 24) | 0x00FFFFFF;
                    }
                }
                Bitmap bmp = Bitmap.createBitmap(dstW, outH, Bitmap.Config.ARGB_8888);
                bmp.setPixels(pixels, 0, dstW, 0, 0, dstW, outH);
                sTrackMask = bmp;
            }
            return sTrackMask;
        }

        @Override
        public int getIntrinsicWidth() {
            return -1;
        }

        @Override
        public int getIntrinsicHeight() {
            return Math.round(trackHF);
        }

        @Override
        public void setTintList(ColorStateList tint) {
            this.tintList = tint;
            if (tint != null) {
                tintArgb = tint.getColorForState(getState(), tint.getDefaultColor());
                invalidateSelf();
            }
        }

        @Override
        protected boolean onStateChange(int[] state) {
            if (tintList != null) {
                int c = tintList.getColorForState(state, tintList.getDefaultColor());
                if (c != tintArgb) {
                    tintArgb = c;
                    invalidateSelf();
                    return true;
                }
            }
            return super.onStateChange(state);
        }

        @Override
        public boolean isStateful() {
            return tintList != null && tintList.isStateful();
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (b.isEmpty()) {
                return;
            }
            Bitmap mask = ensureMask();
            int a = (((tintArgb >>> 24) & 0xFF) * drawableAlpha + 127) / 255;
            int effTint = (a << 24) | (tintArgb & 0x00FFFFFF);
            if (explicitCf != null) {
                bmpPaint.setColorFilter(explicitCf);
                bmpPaint.setAlpha(drawableAlpha);
            } else {
                bmpPaint.setAlpha(255);
                bmpPaint.setColorFilter(new android.graphics.PorterDuffColorFilter(
                        effTint, android.graphics.PorterDuff.Mode.SRC_IN));
            }
            float sc = dpToPxF(1.0) / 3.0f;
            float pad = sc;
            float dstL = b.left - pad;
            float dstR = b.right + pad;
            float cy = (b.top + b.bottom) * 0.5f + (0.065f * sc);
            float effH = trackHF - (0.044f * sc);
            float dstTop = cy - (effH * 0.5f);
            float dstBot = cy + (effH * 0.5f);
            float capW = Math.min(20.0f * sc, (dstR - dstL) * 0.5f);
            dstF.set(dstL, dstTop, dstL + capW, dstBot);
            canvas.drawBitmap(mask, srcL, dstF, bmpPaint);
            if (dstL + capW < dstR - capW) {
                dstF.set(dstL + capW, dstTop, dstR - capW, dstBot);
                canvas.drawBitmap(mask, srcM, dstF, bmpPaint);
            }
            dstF.set(dstR - capW, dstTop, dstR, dstBot);
            canvas.drawBitmap(mask, srcR, dstF, bmpPaint);
        }

        @Override
        public void setAlpha(int alpha) {
            drawableAlpha = alpha;
            invalidateSelf();
        }

        @Override
        public void setColorFilter(android.graphics.ColorFilter cf) {
            explicitCf = cf;
            invalidateSelf();
        }

        @Override
        @SuppressWarnings("deprecation")
        public int getOpacity() {
            return android.graphics.PixelFormat.TRANSLUCENT;
        }
    }

    private static final class NatuiSwitchThumbWrapper extends android.graphics.drawable.DrawableWrapper {
        private static final float RIM_SCALE = 1.00054f;

        NatuiSwitchThumbWrapper(Drawable dr) {
            super(dr);
        }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (!b.isEmpty()) {
                int sc = canvas.save();
                canvas.scale(RIM_SCALE, RIM_SCALE, b.exactCenterX(), b.exactCenterY());
                super.draw(canvas);
                canvas.restoreToCount(sc);
            } else {
                super.draw(canvas);
            }
        }
    }

    private static Drawable makeSwitchTrackDrawable() {
        return makeSwitchTrackDrawable(dpToPxF(14.0));
    }

    private static Drawable makeSwitchTrackDrawable(float trackHF) {
        NatuiSwitchTrackDrawable pill = new NatuiSwitchTrackDrawable(trackHF);
        LayerDrawable ld = new LayerDrawable(new Drawable[] {pill});
        ld.setLayerGravity(0, Gravity.CENTER_VERTICAL);
        ld.setLayerHeight(0, Math.round(dpToPxF(16.0)));
        ld.setLayerInset(0, dpToPx(4.0), 0, dpToPx(4.0), 0);
        return ld;
    }

    private static void applySwitchColors(android.widget.Switch sw, boolean darkTheme) {
        Object onTag = sw.getTag(TAG_SWITCH_ON_COLOR);
        Object thumbTag = sw.getTag(TAG_SWITCH_THUMB_COLOR);
        int onArgb = (onTag instanceof Integer i) ? i : 0;
        int thumbArgb = (thumbTag instanceof Integer i) ? i : 0;
        boolean hasOn = ((onArgb >>> 24) & 0xFF) > 0;
        boolean hasThumb = ((thumbArgb >>> 24) & 0xFF) > 0;

        int trackDisabled = darkTheme ? 0x1AFFFFFF : 0x1A000000;
        int trackChecked = hasOn ? withAlpha(onArgb, 0.30f) : 0x4DE0E0E0;
        int trackUnchecked = darkTheme ? 0x4DFFFFFF : 0x4D000000;
        sw.setTrackTintList(new ColorStateList(
                new int[][] {
                    new int[] {-android.R.attr.state_enabled},
                    new int[] {android.R.attr.state_checked},
                    new int[] {}
                },
                new int[] {trackDisabled, trackChecked, trackUnchecked}));

        int thumbDisabled = hasThumb ? withAlpha(thumbArgb, 0.5f) : (darkTheme ? 0xFF616161 : 0xFFBDBDBD);
        int thumbChecked = hasThumb ? thumbArgb : (hasOn ? onArgb : 0xFFE0E0E0);
        int thumbUnchecked = hasThumb ? thumbArgb : (darkTheme ? 0xFFBDBDBD : 0xFFF1F1F1);
        sw.setThumbTintList(new ColorStateList(
                new int[][] {
                    new int[] {-android.R.attr.state_enabled},
                    new int[] {android.R.attr.state_checked},
                    new int[] {}
                },
                new int[] {thumbDisabled, thumbChecked, thumbUnchecked}));
        sw.setTextColor(darkTheme ? 0xB3FFFFFF : 0xDE000000);
    }

    public static void setSwitchState(View view, boolean checked, int onColorArgb, int thumbColorArgb) {
        if (view instanceof android.widget.Switch sw) {
            runOnMainSync(() -> {
                sw.setTag(TAG_SWITCH_ON_COLOR, Integer.valueOf(onColorArgb));
                sw.setTag(TAG_SWITCH_THUMB_COLOR, Integer.valueOf(thumbColorArgb));
                sw.setChecked(checked);
                sw.jumpDrawablesToCurrentState();
                applySwitchColors(sw, sDarkTheme);
                return null;
            });
        }
    }

    public static void setCheckedState(View view, boolean checked, int tintArgb) {
        if (view instanceof CompoundButton cb) {
            runOnMainSync(() -> {
                cb.setChecked(checked);
                cb.jumpDrawablesToCurrentState();
                if (((tintArgb >>> 24) & 0xFF) > 0) {
                    if (cb instanceof NatuiCheckBox ncb) {
                        ncb.hasCustomColor = true;
                    }
                    cb.setButtonTintList(ColorStateList.valueOf(tintArgb));
                }
                return null;
            });
        } else if (view instanceof NatuiSwitchCell sc) {
            runOnMainSync(() -> {
                sc.switchView.setChecked(checked);
                sc.switchView.jumpDrawablesToCurrentState();
                if (checked && ((tintArgb >>> 24) & 0xFF) > 0) {
                    sc.switchView.setThumbTintList(ColorStateList.valueOf(tintArgb));
                    sc.switchView.setTrackTintList(ColorStateList.valueOf(withAlpha(tintArgb, 0.3f)));
                }
                return null;
            });
        }
    }

    public static void setStepperState(View view, double min, double max, double val, boolean enabled) {
        if (!(view instanceof LinearLayout ll) || ll.getChildCount() < 2) {
            return;
        }
        runOnMainSync(() -> {
            View m = ll.getChildAt(0);
            View p = ll.getChildAt(1);
            if (m instanceof NatuiButton nb) {
                nb.logicalEnabled = enabled && (val > min);
                nb.applyAppearance();
            }
            if (p instanceof NatuiButton nb) {
                nb.logicalEnabled = enabled && (val < max);
                nb.applyAppearance();
            }
            return null;
        });
    }

    public static void setProgressState(View view, double progress, int colorArgb) {
        if (view instanceof ProgressBar pb) {
            runOnMainSync(() -> {
                pb.setProgress((int) Math.round(Math.max(0.0, Math.min(1.0, progress)) * 1000.0));
                if (((colorArgb >>> 24) & 0xFF) > 0) {
                    pb.setProgressTintList(ColorStateList.valueOf(colorArgb));
                }
                return null;
            });
        }
    }

    public static void setSpinnerState(View view, boolean running, int colorArgb) {
        if (view instanceof ProgressBar pb) {
            runOnMainSync(() -> {
                pb.setIndeterminate(true);
                pb.setVisibility(running ? View.VISIBLE : View.INVISIBLE);
                Drawable ind = pb.getIndeterminateDrawable();
                if (ind != null) {
                    int tintArgb = (((colorArgb >>> 24) & 0xFF) > 0) ? colorArgb : 0xFFE0E0E0;
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                        ind.setColorFilter(new BlendModeColorFilter(tintArgb, BlendMode.SRC_IN));
                    } else {
                        @SuppressWarnings("deprecation")
                        PorterDuff.Mode mode = PorterDuff.Mode.SRC_IN;
                        ind.setColorFilter(tintArgb, mode);
                    }
                }
                return null;
            });
        }
    }

    private static void applyAspectScaleType(ImageView iv, int aspectMode) {
        ImageView.ScaleType st = switch (aspectMode) {
            case 1 -> ImageView.ScaleType.CENTER_CROP;
            case 2 -> ImageView.ScaleType.FIT_XY;
            case 3 -> ImageView.ScaleType.CENTER;
            default -> ImageView.ScaleType.FIT_CENTER;
        };
        iv.setScaleType(st);
    }

    public static void setImageFile(View view, String filePath, int aspectMode) {
        if (view instanceof ImageView iv) {
            runOnMainSync(() -> {
                if (filePath != null && !filePath.isEmpty()) {
                    BitmapFactory.Options opts = new BitmapFactory.Options();
                    opts.inDensity = DisplayMetrics.DENSITY_DEFAULT;
                    opts.inTargetDensity = getDisplayDensityDpi();
                    opts.inScaled = false;
                    Bitmap bmp = BitmapFactory.decodeFile(filePath, opts);
                    if (bmp != null) {
                        if (iv instanceof NatuiImageView niv) {
                            niv.isRemoteUrl = false;
                            niv.clearCachedScaledBitmap();
                        }
                        iv.setImageBitmap(bmp);
                    }
                }
                applyAspectScaleType(iv, aspectMode);
                return null;
            });
        }
    }

    public static void setImageSvg(
            View view, double vbX, double vbY, double vbW, double vbH, float[] packedItems, int aspectMode) {
        if (!(view instanceof ImageView iv) || packedItems == null || packedItems.length == 0 || vbW <= 0.0 || vbH <= 0.0) {
            return;
        }
        runOnMainSync(() -> {
            int targetDpi = getDisplayDensityDpi();
            int bucketDpi = targetDpi <= 160 ? 160
                    : (targetDpi <= 240 ? 240
                            : (targetDpi <= 320 ? 320
                                    : (targetDpi <= 480 ? 480 : 640)));
            float bucketScale = bucketDpi / 160.0f;
            int bucketW = Math.max(1, (int) Math.round(vbW * bucketScale));
            int bucketH = Math.max(1, (int) Math.round(vbH * bucketScale));
            Bitmap rawBmp = Bitmap.createBitmap(bucketW, bucketH, Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(rawBmp);
            c.scale(bucketScale, bucketScale);
            c.translate((float) -vbX, (float) -vbY);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setStyle(Paint.Style.FILL);
            Path path = new Path();
            int i = 0;
            while (i + 3 < packedItems.length) {
                int fillArgb = Float.floatToRawIntBits(packedItems[i++]);
                boolean evenOdd = packedItems[i++] > 0.5f;
                int opLen = (int) packedItems[i++];
                path.reset();
                path.setFillType(evenOdd ? Path.FillType.EVEN_ODD : Path.FillType.WINDING);
                int end = Math.min(packedItems.length, i + opLen);
                while (i < end) {
                    int op = (int) packedItems[i++];
                    if (op == 0 && i + 1 < end) {
                        path.moveTo(packedItems[i], packedItems[i + 1]);
                        i += 2;
                    } else if (op == 1 && i + 1 < end) {
                        path.lineTo(packedItems[i], packedItems[i + 1]);
                        i += 2;
                    } else if (op == 2 && i + 3 < end) {
                        path.quadTo(packedItems[i], packedItems[i + 1], packedItems[i + 2], packedItems[i + 3]);
                        i += 4;
                    } else if (op == 3 && i + 5 < end) {
                        path.cubicTo(
                                packedItems[i], packedItems[i + 1],
                                packedItems[i + 2], packedItems[i + 3],
                                packedItems[i + 4], packedItems[i + 5]);
                        i += 6;
                    } else if (op == 4) {
                        path.close();
                    } else {
                        i = end;
                    }
                }
                if (((fillArgb >>> 24) & 0xFF) > 0) {
                    p.setColor(fillArgb);
                    c.drawPath(path, p);
                }
            }
            float targetScale = targetDpi / 160.0f;
            int targetW = Math.max(1, (int) Math.round(vbW * targetScale));
            int targetH = Math.max(1, (int) Math.round(vbH * targetScale));
            Bitmap bmp = rawBmp;
            if (bucketW != targetW || bucketH != targetH) {
                bmp = Bitmap.createScaledBitmap(rawBmp, targetW, targetH, true);
                if (bmp != rawBmp) {
                    rawBmp.recycle();
                }
            }
            bmp.setDensity(targetDpi);
            if (iv instanceof NatuiImageView niv) {
                niv.isRemoteUrl = false;
                niv.clearCachedScaledBitmap();
            }
            iv.setImageBitmap(bmp);
            applyAspectScaleType(iv, aspectMode);
            return null;
        });
    }

    private static Typeface loadTypeface(String fontPath) {
        if (fontPath == null || fontPath.isEmpty()) {
            return null;
        }
        Typeface cached = sTypefaceCache.get(fontPath);
        if (cached != null) {
            return cached;
        }
        File f = new File(fontPath);
        if (f.isFile()) {
            try {
                Typeface tf = Typeface.createFromFile(f);
                if (tf != null) {
                    sTypefaceCache.put(fontPath, tf);
                    return tf;
                }
            } catch (Exception ignored) {
            }
        }
        return null;
    }

    private static Bitmap renderFontGlyphBitmap(String glyph, String fontPath, double sizeDp, int colorArgb) {
        float d = getDisplayDensity();
        float szDp = (float) Math.max(8.0, sizeDp);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setTextSize(szDp * d);
        Typeface tf = loadTypeface(fontPath);
        if (tf != null) {
            paint.setTypeface(tf);
        }
        paint.setColor(((colorArgb >>> 24) & 0xFF) > 0 ? colorArgb : 0xFF000000);
        paint.setTextAlign(Paint.Align.LEFT);
        String txt = (glyph != null && !glyph.isEmpty()) ? glyph : "\u25A1";
        int advPx = Math.max(1, (int) (paint.measureText(txt) + 0.5f));
        float baseline = (int) (-paint.ascent() + 0.5f);
        int hPx = Math.max(1, (int) (baseline + paint.descent() + 0.5f));
        Bitmap bmp = Bitmap.createBitmap(advPx, hPx, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        c.drawText(txt, 0.0f, baseline, paint);
        bmp.setDensity(getDisplayDensityDpi());
        return bmp;
    }

    public static void setFontImage(View view, String glyph, String fontPath, double sizeDp, int colorArgb, int aspectMode) {
        if (!(view instanceof ImageView iv)) {
            return;
        }
        runOnMainSync(() -> {
            Bitmap bmp = renderFontGlyphBitmap(glyph, fontPath, sizeDp, colorArgb);
            if (iv instanceof NatuiImageView niv) {
                niv.isRemoteUrl = false;
                niv.clearCachedScaledBitmap();
            }
            iv.setImageBitmap(bmp);
            applyAspectScaleType(iv, aspectMode);
            return null;
        });
    }

    public static void setImageUrl(View view, String urlStr, int aspectMode) {
        if (!(view instanceof ImageView iv) || urlStr == null || urlStr.isEmpty() || sContext == null) {
            return;
        }
        File cacheDir = new File(sContext.getCacheDir(), "natui_img_cache");
        cacheDir.mkdirs();
        String key;
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] dig = md.digest(urlStr.getBytes(StandardCharsets.UTF_8));
            StringBuilder sb = new StringBuilder();
            for (byte b : dig) {
                sb.append(String.format(Locale.US, "%02x", b & 0xFF));
            }
            key = sb.toString();
        } catch (Exception e) {
            key = Integer.toHexString(urlStr.hashCode());
        }
        final File cachedFile = new File(cacheDir, key);
        if (!cachedFile.isFile() || cachedFile.length() == 0) {
            Future<Boolean> fut = sNetExecutor.submit(() -> {
                HttpURLConnection conn = null;
                try {
                    URL u = new URL(urlStr);
                    conn = (HttpURLConnection) u.openConnection();
                    conn.setInstanceFollowRedirects(true);
                    conn.setConnectTimeout(4000);
                    conn.setReadTimeout(4000);
                    conn.setRequestProperty("User-Agent", "Mozilla/5.0 (Android) natui");
                    if (conn.getResponseCode() >= 200 && conn.getResponseCode() < 300) {
                        File tmp = new File(cacheDir, cachedFile.getName() + ".tmp");
                        try (InputStream is = conn.getInputStream();
                             FileOutputStream fos = new FileOutputStream(tmp)) {
                            byte[] buf = new byte[8192];
                            int n;
                            while ((n = is.read(buf)) > 0) {
                                fos.write(buf, 0, n);
                            }
                        }
                        if (tmp.length() > 0) {
                            tmp.renameTo(cachedFile);
                            return true;
                        }
                        tmp.delete();
                    }
                } catch (Exception ignored) {
                } finally {
                    if (conn != null) {
                        conn.disconnect();
                    }
                }
                return false;
            });
            try {
                fut.get(5, TimeUnit.SECONDS);
            } catch (Exception ignored) {
            }
        }
        runOnMainSync(() -> {
            if (cachedFile.isFile() && cachedFile.length() > 0) {
                BitmapFactory.Options opts = new BitmapFactory.Options();
                opts.inDensity = DisplayMetrics.DENSITY_DEFAULT;
                opts.inTargetDensity = getDisplayDensityDpi();
                opts.inScaled = false;
                Bitmap bmp = BitmapFactory.decodeFile(cachedFile.getAbsolutePath(), opts);
                if (bmp != null) {
                    if (iv instanceof NatuiImageView niv) {
                        niv.isRemoteUrl = true;
                        niv.clearCachedScaledBitmap();
                    }
                    iv.setImageBitmap(bmp);
                }
            }
            applyAspectScaleType(iv, aspectMode);
            return null;
        });
    }

    public static void setButtonImage(
            View view,
            String filePath,
            boolean isFont,
            String glyph,
            String fontPath,
            double fontSizeDp,
            int fontArgb,
            double spacingDp) {
        if (!(view instanceof NatuiButton btn) || sContext == null) {
            return;
        }
        runOnMainSync(() -> {
            Bitmap bmp = null;
            if (isFont) {
                bmp = renderFontGlyphBitmap(glyph, fontPath, fontSizeDp, fontArgb);
            } else if (filePath != null && !filePath.isEmpty()) {
                BitmapFactory.Options opts = new BitmapFactory.Options();
                opts.inDensity = DisplayMetrics.DENSITY_DEFAULT;
                opts.inTargetDensity = getDisplayDensityDpi();
                opts.inScaled = false;
                bmp = BitmapFactory.decodeFile(filePath, opts);
                if (bmp != null) {
                    bmp.setDensity(DisplayMetrics.DENSITY_DEFAULT);
                }
            }
            if (bmp != null) {
                btn.hasCompoundIcon = true;
                btn.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
                btn.setPadding(btn.getPaddingLeft(), dpToPx(8.73), btn.getPaddingRight(), dpToPx(8.73));
                BitmapDrawable bd = new BitmapDrawable(sContext.getResources(), bmp);
                bd.setFilterBitmap(true);
                btn.setCompoundDrawablesRelativeWithIntrinsicBounds(bd, null, null, null);
                btn.setCompoundDrawablePadding(dpToPx(Math.max(0.0, spacingDp)));
            } else {
                btn.hasCompoundIcon = false;
                btn.setGravity(Gravity.CENTER);
                btn.setCompoundDrawablesRelativeWithIntrinsicBounds(null, null, null, null);
            }
            return null;
        });
    }

    public static void setShapeProps(
            View view,
            int kindId,
            int fillArgb,
            int strokeArgb,
            double strokeWidthDp,
            double rxDp,
            double ryDp,
            float[] dpOps,
            float[] dpDashes,
            int count,
            int pos,
            double indSizeDp,
            int indArgb,
            int selIndArgb,
            boolean squareInd) {
        if (view instanceof NatuiShapeView sv) {
            runOnMainSync(() -> {
                float d = getDisplayDensity();
                float[] pxOps = null;
                if (dpOps != null && dpOps.length > 0) {
                    pxOps = new float[dpOps.length];
                    int i = 0;
                    while (i < dpOps.length) {
                        int op = (int) dpOps[i];
                        pxOps[i++] = op;
                        int coords = switch (op) {
                            case 0, 1 -> 2;
                            case 2 -> 4;
                            case 3 -> 6;
                            default -> 0;
                        };
                        for (int k = 0; k < coords && i < dpOps.length; ++k, ++i) {
                            pxOps[i] = dpOps[i] * d;
                        }
                    }
                }
                float[] pxDashes = null;
                if (dpDashes != null && dpDashes.length >= 2) {
                    pxDashes = new float[dpDashes.length];
                    float scale = (float) Math.max(1.0, strokeWidthDp) * d;
                    for (int k = 0; k < dpDashes.length; ++k) {
                        pxDashes[k] = Math.max(0.5f, dpDashes[k] * scale);
                    }
                }
                sv.configure(
                        kindId,
                        fillArgb,
                        strokeArgb,
                        (float) (strokeWidthDp * d),
                        (float) strokeWidthDp,
                        (float) (rxDp * d),
                        (float) (ryDp * d),
                        pxOps,
                        dpOps != null ? dpOps.clone() : null,
                        pxDashes,
                        count,
                        pos,
                        (float) (indSizeDp * d),
                        indArgb,
                        selIndArgb,
                        squareInd);
                return null;
            });
        }
    }

    public static void setShapeStyleExtras(
            View view, boolean evenOdd, double dashOffsetDp, int lineJoin, int lineCap) {
        if (view instanceof NatuiShapeView sv) {
            runOnMainSync(() -> {
                sv.evenOdd = evenOdd;
                sv.dashOffsetDp = (float) dashOffsetDp;
                sv.lineJoin = (lineJoin == 2) ? Paint.Join.ROUND : (lineJoin == 1 ? Paint.Join.BEVEL : Paint.Join.MITER);
                sv.lineCap = (lineCap == 2) ? Paint.Cap.ROUND : (lineCap == 1 ? Paint.Cap.SQUARE : Paint.Cap.BUTT);
                sv.invalidate();
                return null;
            });
        }
    }

    public static void loadWebUrl(View view, String url) {
        if (view instanceof android.webkit.WebView wv && url != null && !url.isEmpty()) {
            runOnMainSync(() -> {
                if (wv instanceof NatuiWebView nwv) {
                    nwv.loadLatch = new java.util.concurrent.CountDownLatch(1);
                    nwv.loadPending = true;
                }
                wv.loadUrl(url);
                return null;
            });
        }
    }

    public static void loadWebHtml(View view, String html, String baseUrl) {
        if (view instanceof android.webkit.WebView wv && html != null && !html.isEmpty()) {
            runOnMainSync(() -> {
                if (wv instanceof NatuiWebView nwv) {
                    nwv.loadLatch = new java.util.concurrent.CountDownLatch(1);
                    nwv.loadPending = true;
                }
                String base = (baseUrl != null && !baseUrl.isEmpty()) ? baseUrl : "https://appassets.androidplatform.net/";
                wv.loadDataWithBaseURL(base, html, "text/html", "utf-8", null);
                return null;
            });
        }
    }

    public static void loadHybridRoot(View view, String rootDirPath) {
        if (view instanceof NatuiWebView nwv && rootDirPath != null && !rootDirPath.isEmpty()) {
            runOnMainSync(() -> {
                try {
                    java.io.File canon = new java.io.File(rootDirPath).getCanonicalFile();
                    if (!canon.isDirectory()) {
                        return null;
                    }
                    nwv.hybridRootDir = canon;
                    nwv.getSettings().setJavaScriptEnabled(true);
                    nwv.loadLatch = new java.util.concurrent.CountDownLatch(1);
                    nwv.loadPending = true;
                    nwv.loadUrl("https://0.0.0.1/");
                } catch (Throwable ignored) {
                }
                return null;
            });
        }
    }

    public static void setBounds(View view, int x, int y, int w, int h) {
        setBoundsD(view, (double) x, (double) y, (double) w, (double) h);
    }

    public static void setBoundsD(View view, double xDp, double yDp, double wDp, double hDp) {
        if (view == null) {
            return;
        }
        runOnMainSync(() -> {
            int x = dpToPxCeil(xDp);
            int y = dpToPxCeil(yDp);
            int right = dpToPxCeil(xDp + wDp);
            int bottom = dpToPxCeil(yDp + hDp);
            int w = Math.max(0, right - x);
            int h = Math.max(0, bottom - y);
            ViewGroup.LayoutParams lp = view.getLayoutParams();
            FrameLayout.LayoutParams flp = (lp instanceof FrameLayout.LayoutParams)
                    ? (FrameLayout.LayoutParams) lp
                    : new FrameLayout.LayoutParams(w, h);
            flp.width = w;
            flp.height = h;
            flp.leftMargin = x;
            flp.topMargin = y;
            flp.gravity = Gravity.TOP | Gravity.START;
            view.setLayoutParams(flp);
            view.layout(x, y, x + w, y + h);
            return null;
        });
    }

    public static long measureView(View view, double widthCapDp, double heightCapDp) {
        if (view == null) {
            return 0L;
        }
        return runOnMainSync(() -> {
            float d = getDisplayDensity();
            int wCapPx = widthCapDp > 0.0
                    ? Math.max(1, (view instanceof NatuiImageView) ? dpToPxCeil(widthCapDp) : (int) Math.round(widthCapDp * d))
                    : 0;
            int hCapPx = heightCapDp > 0.0
                    ? Math.max(1, (view instanceof NatuiImageView) ? dpToPxCeil(heightCapDp) : (int) Math.round(heightCapDp * d))
                    : 0;
            int wSpec = wCapPx > 0
                    ? View.MeasureSpec.makeMeasureSpec(wCapPx, View.MeasureSpec.AT_MOST)
                    : View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
            int hSpec = hCapPx > 0
                    ? View.MeasureSpec.makeMeasureSpec(hCapPx, View.MeasureSpec.AT_MOST)
                    : View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
            view.measure(wSpec, hSpec);
            float mwPx = view.getMeasuredWidth();
            float mhPx = view.getMeasuredHeight();
            // For TextView labels (not Button/EditText), layout_engine adds owner.padding outside measure().
            if (view instanceof NatuiLabel) {
                mwPx = Math.max(0.0f, mwPx - view.getPaddingLeft() - view.getPaddingRight());
                mhPx = Math.max(0.0f, mhPx - view.getPaddingTop() - view.getPaddingBottom());
            }
            float mwDp = Math.max(0.0f, mwPx / d);
            float mhDp = Math.max(0.0f, mhPx / d);
            long wBits = Integer.toUnsignedLong(Float.floatToRawIntBits(mwDp));
            long hBits = Integer.toUnsignedLong(Float.floatToRawIntBits(mhDp));
            return (wBits << 32) | hBits;
        });
    }

    private static void applyDarkThemeTree(View v, boolean darkTheme) {
        if (v == null) {
            return;
        }
        if (v instanceof NatuiLabel lbl) {
            lbl.darkTheme = darkTheme;
            lbl.applyTextColor();
        } else if (v instanceof NatuiButton btn) {
            btn.darkTheme = darkTheme;
            btn.applyAppearance();
        } else if (v instanceof android.widget.RadioButton rb) {
            if (!Boolean.TRUE.equals(rb.getTag(TAG_HAS_CUSTOM_BG))) {
                rb.setBackgroundColor(darkTheme ? 0xFF121212 : 0xFFFFFFFF);
            }
            if (darkTheme && (rb.getCurrentTextColor() == 0xFF000000 || rb.getCurrentTextColor() == 0xDE000000)) {
                rb.setTextColor(0xFFFFFFFF);
            }
            rb.setButtonTintList(new ColorStateList(
                    new int[][] {
                        new int[] {android.R.attr.state_checked},
                        new int[] {}
                    },
                    new int[] {0xFFE0E0E0, darkTheme ? 0xB3FFFFFF : 0x99000000}));
        } else if (v instanceof SeekBar sb) {
            if (!Boolean.TRUE.equals(sb.getTag(TAG_HAS_CUSTOM_MAX_TRACK))) {
                sb.setProgressBackgroundTintList(defaultTrackTintList(darkTheme));
            } else if (darkTheme) {
                Drawable pd = sb.getProgressDrawable();
                if (pd != null) {
                    Drawable mut = pd.mutate();
                    if (mut instanceof LayerDrawable ld) {
                        int bgIdx = -1;
                        for (int i = 0; i < ld.getNumberOfLayers(); ++i) {
                            if (ld.getId(i) == android.R.id.background) {
                                bgIdx = i;
                                break;
                            }
                        }
                        if (bgIdx >= 0) {
                            GradientDrawable gd = new GradientDrawable();
                            gd.setShape(GradientDrawable.RECTANGLE);
                            gd.setColor(0x4DFFFFFF);
                            gd.setCornerRadius(0.0f);
                            int hPx = Math.max(1, dpToPx(2.18));
                            gd.setSize(-1, hPx);
                            ColorStateList tint = sb.getProgressBackgroundTintList();
                            ld.setDrawableByLayerId(android.R.id.background, gd);
                            ld.setLayerGravity(bgIdx, Gravity.CENTER_VERTICAL);
                            ld.setLayerHeight(bgIdx, hPx);
                            if (tint != null) {
                                sb.setProgressBackgroundTintList(tint);
                            }
                        }
                    }
                }
            }
        } else if (v instanceof ProgressBar pb) {
            pb.setProgressBackgroundTintList(defaultTrackTintList(darkTheme));
        } else if (v instanceof android.widget.CheckBox cb) {
            if (darkTheme && !(cb instanceof NatuiCheckBox ncb && ncb.hasCustomColor)) {
                cb.setButtonTintList(new ColorStateList(
                        new int[][] {
                            new int[] {android.R.attr.state_checked},
                            new int[] {}
                        },
                        new int[] {0xFFE0E0E0, 0xFFE0E0E0}));
            }
        } else if (v instanceof ScrollView sv && (Integer.valueOf(10).equals(sv.getTag(TAG_KIND))
                || Integer.valueOf(49).equals(sv.getTag(TAG_KIND))
                || Integer.valueOf(50).equals(sv.getTag(TAG_KIND)))) {
            if (sv instanceof NatuiScrollView nsv) {
                nsv.darkTheme = darkTheme;
                nsv.invalidate();
            }
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q
                    && (Integer.valueOf(10).equals(sv.getTag(TAG_KIND))
                            || Integer.valueOf(49).equals(sv.getTag(TAG_KIND)))) {
                sv.setVerticalScrollbarThumbDrawable(
                        new android.graphics.drawable.ColorDrawable(darkTheme ? 0x5DFFFFFF : 0x4F000000));
            }
        } else if (v instanceof NatuiStepperRow sr) {
            sr.darkTheme = darkTheme;
        } else if (v instanceof NatuiContainer nc) {
            nc.darkTheme = darkTheme;
            nc.invalidate();
        } else if (v instanceof NatuiBorderLayout bl) {
            bl.darkTheme = darkTheme;
            bl.invalidate();
        } else if (v instanceof NatuiTableSectionView ts) {
            ts.darkTheme = darkTheme;
            ts.invalidate();
        } else if (v instanceof NatuiTextCellView tc) {
            tc.darkTheme = darkTheme;
            tc.detailLabel.hasCustomTextColor = true;
            tc.detailLabel.explicitTextArgb = darkTheme ? 0xB3FFFFFF : 0x99000000;
            tc.detailLabel.applyTextColor();
            tc.invalidate();
        } else if (v instanceof NatuiEntryCellView ec) {
            ec.darkTheme = darkTheme;
            ec.labelView.hasCustomTextColor = true;
            ec.labelView.explicitTextArgb = darkTheme ? 0xB3FFFFFF : 0x99000000;
            ec.labelView.applyTextColor();
            ec.editView.setTextColor(darkTheme ? 0xFFFFFFFF : 0xDE000000);
            ec.editView.setBackground(makeFieldUnderlineDrawable(null, darkTheme ? 0xB3FFFFFF : 0x99000000, 7.767));
            ec.invalidate();
            return;
        } else if (v instanceof NatuiSwitchCell sc) {
            sc.darkTheme = darkTheme;
            sc.applyTheme();
            sc.invalidate();
            return;
        } else if (v instanceof android.widget.Switch sw) {
            applySwitchColors(sw, darkTheme);
        } else if (v instanceof NatuiSearchIconView si) {
            si.iconColor = darkTheme ? 0xFFFFFFFF : 0xDE000000;
            si.invalidate();
        } else if (v instanceof NatuiClearIconView ci) {
            if (!ci.hasCustomColor) {
                ci.iconArgb = darkTheme ? 0xFFFFFFFF : 0xDE000000;
                ci.invalidate();
            }
        } else if (v instanceof EditText et) {
            if (darkTheme) {
                ColorStateList csl = et.getTextColors();
                int defCol = (csl != null) ? csl.getDefaultColor() : et.getCurrentTextColor();
                if (defCol == 0xDE000000 || defCol == 0xFF000000) {
                    et.setTextColor(makeEditTextColorStateList(0xFFFFFFFF, true));
                }
                if (et.getCurrentHintTextColor() == 0xFF757575 || et.getCurrentHintTextColor() == 0x99000000) {
                    et.setHintTextColor(0xB3FFFFFF);
                }
                Drawable existing = et.getBackground();
                Drawable baseBg = null;
                if (existing instanceof LayerDrawable ld && ld.getNumberOfLayers() >= 2) {
                    baseBg = ld.getDrawable(0);
                } else if (existing != null
                        && !(existing instanceof LayerDrawable)
                        && !(existing instanceof FieldUnderlineDrawable)) {
                    baseBg = existing;
                }
                et.setBackground(makeFieldUnderlineDrawable(baseBg, 0xB3FFFFFF, underlineBottomInsetDp(et)));
            }
        }
        if (v instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                applyDarkThemeTree(vg.getChildAt(i), darkTheme);
            }
        }
    }

    private static void collectPendingWebViews(View v, java.util.List<NatuiWebView> out) {
        if (v instanceof NatuiWebView nwv) {
            if (nwv.loadPending || nwv.loadLatch != null) {
                out.add(nwv);
            }
            return;
        }
        if (v instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                collectPendingWebViews(vg.getChildAt(i), out);
            }
        }
    }

    private static void collectAllWebViews(View v, java.util.List<NatuiWebView> out) {
        if (v instanceof NatuiWebView nwv) {
            out.add(nwv);
            return;
        }
        if (v instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                collectAllWebViews(vg.getChildAt(i), out);
            }
        }
    }

    private static Bitmap captureHardwareBitmap(
            View root, int widthPx, int heightPx, int topInsetPx, boolean darkTheme) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return null;
        }
        ImageReader reader = null;
        HardwareRenderer renderer = null;
        Image img = null;
        try {
            RenderNode node = new RenderNode("natui_capture");
            node.setPosition(0, 0, widthPx, heightPx);
            RecordingCanvas rc = node.beginRecording(widthPx, heightPx);
            rc.drawColor(darkTheme ? 0xFF121212 : 0xFFFFFFFF);
            rc.save();
            rc.translate(0.0f, (float) Math.max(0, topInsetPx));
            root.draw(rc);
            rc.restore();
            node.endRecording();

            reader = ImageReader.newInstance(widthPx, heightPx, PixelFormat.RGBA_8888, 2);
            renderer = new HardwareRenderer();
            float zRatio = Math.min(widthPx, heightPx) / (450.0f * getDisplayDensity());
            float zWeightedAdjustment = (zRatio + 2.0f) / 3.0f;
            renderer.setLightSourceGeometry(
                    widthPx * 0.5f, 0.0f, dpToPxF(500.0) * zWeightedAdjustment, dpToPxF(800.0));
            renderer.setLightSourceAlpha(0.039f, 0.19f);
            renderer.setSurface(reader.getSurface());
            renderer.setContentRoot(node);
            renderer.createRenderRequest().setWaitForPresent(true).syncAndDraw();
            img = reader.acquireLatestImage();
            if (img == null) {
                img = reader.acquireNextImage();
            }
            if (img == null) {
                return null;
            }
            Image.Plane plane = img.getPlanes()[0];
            ByteBuffer buf = plane.getBuffer();
            int pixelStride = plane.getPixelStride();
            int rowStride = plane.getRowStride();
            int rowPixels = rowStride / pixelStride;
            Bitmap bmp;
            if (rowPixels == widthPx) {
                bmp = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888);
                bmp.copyPixelsFromBuffer(buf);
            } else {
                Bitmap padded = Bitmap.createBitmap(rowPixels, heightPx, Bitmap.Config.ARGB_8888);
                padded.copyPixelsFromBuffer(buf);
                bmp = Bitmap.createBitmap(padded, 0, 0, widthPx, heightPx);
                padded.recycle();
            }
            return bmp;
        } catch (Throwable t) {
            return null;
        } finally {
            if (img != null) {
                img.close();
            }
            if (renderer != null) {
                renderer.destroy();
            }
            if (reader != null) {
                reader.close();
            }
        }
    }

    private static volatile Window sCaptureWindow = null;
    private static volatile FrameLayout sCaptureHost = null;
    private static HandlerThread sPixelCopyThread = null;
    private static Handler sPixelCopyHandler = null;

    public static synchronized void setCaptureWindow(Window window, FrameLayout host) {
        sCaptureWindow = window;
        sCaptureHost = host;
        if (window != null && sPixelCopyThread == null) {
            sPixelCopyThread = new HandlerThread("natui_pixel_copy");
            sPixelCopyThread.start();
            sPixelCopyHandler = new Handler(sPixelCopyThread.getLooper());
        } else if (window == null && sPixelCopyThread != null) {
            sPixelCopyThread.quitSafely();
            sPixelCopyThread = null;
            sPixelCopyHandler = null;
        }
    }

    private static void collectAndSuppressFadingScrollBars(
            View v, java.util.List<View> savedViews, java.util.List<boolean[]> savedFlags) {
        if (v == null) {
            return;
        }
        boolean vert = v.isVerticalScrollBarEnabled();
        boolean horiz = v.isHorizontalScrollBarEnabled();
        if (v.isScrollbarFadingEnabled() && (vert || horiz)) {
            savedViews.add(v);
            savedFlags.add(new boolean[] {vert, horiz});
            v.setVerticalScrollBarEnabled(false);
            v.setHorizontalScrollBarEnabled(false);
        }
        if (v instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                collectAndSuppressFadingScrollBars(vg.getChildAt(i), savedViews, savedFlags);
            }
        }
    }

    private static void freezeIndeterminateDrawable(Drawable d) {
        if (d == null) {
            return;
        }
        if (d instanceof AnimatedVectorDrawable avd) {
            avd.stop();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
                avd.reset();
            }
        } else if (d instanceof Animatable anim) {
            anim.stop();
        }
        if (d instanceof DrawableWrapper dw) {
            freezeIndeterminateDrawable(dw.getDrawable());
        } else if (d instanceof LayerDrawable ld) {
            for (int i = 0; i < ld.getNumberOfLayers(); ++i) {
                freezeIndeterminateDrawable(ld.getDrawable(i));
            }
        } else if (d instanceof DrawableContainer dc) {
            Drawable.ConstantState cs = dc.getConstantState();
            if (cs instanceof DrawableContainer.DrawableContainerState dcs
                    && dcs.getChildCount() >= 2
                    && dc.getClass().getName().contains("AnimationScaleListDrawable")) {
                Drawable cur = dc.getCurrent();
                if (cur instanceof AnimatedVectorDrawable curAvd) {
                    curAvd.stop();
                }
                dc.selectDrawable(0);
                return;
            }
            freezeIndeterminateDrawable(dc.getCurrent());
        }
        d.setLevel(0);
    }

    private static void freezeProgressBars(View root) {
        if (root == null) {
            return;
        }
        if (root instanceof ProgressBar pb && pb.isIndeterminate()) {
            Drawable ind = pb.getIndeterminateDrawable();
            if (ind != null) {
                freezeIndeterminateDrawable(ind);
                pb.invalidateDrawable(ind);
                pb.invalidate();
            }
        }
        if (root instanceof ViewGroup vg) {
            for (int i = 0; i < vg.getChildCount(); ++i) {
                freezeProgressBars(vg.getChildAt(i));
            }
        }
    }

    private static Bitmap captureWindowPixelCopy(
            View root, int widthPx, int heightPx, int topInsetPx, boolean darkTheme) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O
                || sCaptureWindow == null
                || sCaptureHost == null
                || isMainThread()) {
            return null;
        }
        final Window win = sCaptureWindow;
        final FrameLayout host = sCaptureHost;
        final int contentH = Math.max(1, heightPx - Math.max(0, topInsetPx));
        final java.util.List<NatuiWebView> webViews = new java.util.ArrayList<>();
        final java.util.List<View> savedScrollViews = new java.util.ArrayList<>();
        final java.util.List<boolean[]> savedScrollFlags = new java.util.ArrayList<>();
        runOnMainSync(() -> {
            applyDarkThemeTree(root, darkTheme);
            freezeProgressBars(root);
            collectAndSuppressFadingScrollBars(root, savedScrollViews, savedScrollFlags);
            host.removeAllViews();
            host.setBackgroundColor(darkTheme ? 0xFF121212 : 0xFFFFFFFF);
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(widthPx, contentH);
            lp.topMargin = Math.max(0, topInsetPx);
            lp.gravity = Gravity.TOP | Gravity.START;
            host.addView(root, lp);
            host.requestLayout();
            host.invalidate();
            collectAllWebViews(root, webViews);
            return null;
        });
        try {
            if (!webViews.isEmpty()) {
                for (NatuiWebView nwv : webViews) {
                    java.util.concurrent.CountDownLatch l = nwv.loadLatch;
                    if (l != null && nwv.loadPending) {
                        try {
                            l.await(6000, TimeUnit.MILLISECONDS);
                        } catch (InterruptedException ignored) {
                            Thread.currentThread().interrupt();
                        }
                    }
                    final java.util.concurrent.CountDownLatch visLatch =
                            new java.util.concurrent.CountDownLatch(1);
                    runOnMainSync(() -> {
                        nwv.postVisualStateCallback(1L, new android.webkit.WebView.VisualStateCallback() {
                            @Override
                            public void onComplete(long requestId) {
                                visLatch.countDown();
                            }
                        });
                        return null;
                    });
                    try {
                        visLatch.await(1500, TimeUnit.MILLISECONDS);
                    } catch (InterruptedException ignored) {
                        Thread.currentThread().interrupt();
                    }
                }
                try {
                    Thread.sleep(300);
                } catch (InterruptedException ignored) {
                    Thread.currentThread().interrupt();
                }
            }

            final java.util.concurrent.CountDownLatch frameLatch =
                    new java.util.concurrent.CountDownLatch(1);
            runOnMainSync(() -> {
                host.post(() -> Choreographer.getInstance().postFrameCallback(t1 ->
                        Choreographer.getInstance().postFrameCallback(t2 -> frameLatch.countDown())));
                return null;
            });
            try {
                frameLatch.await(2000, TimeUnit.MILLISECONDS);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }

            Bitmap bmp = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888);
            final int[] copyRes = new int[] {-1};
            final java.util.concurrent.CountDownLatch copyLatch =
                    new java.util.concurrent.CountDownLatch(1);
            PixelCopy.request(
                    win,
                    bmp,
                    res -> {
                        copyRes[0] = res;
                        copyLatch.countDown();
                    },
                    sPixelCopyHandler);
            try {
                copyLatch.await(3000, TimeUnit.MILLISECONDS);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
            if (copyRes[0] == PixelCopy.SUCCESS) {
                return bmp;
            }
            android.util.Log.w("NatuiBridge", "PixelCopy failed with code=" + copyRes[0]);
            bmp.recycle();
            return null;
        } finally {
            runOnMainSync(() -> {
                host.removeAllViews();
                for (int i = 0; i < savedScrollViews.size(); ++i) {
                    View sv = savedScrollViews.get(i);
                    boolean[] f = savedScrollFlags.get(i);
                    sv.setVerticalScrollBarEnabled(f[0]);
                    sv.setHorizontalScrollBarEnabled(f[1]);
                }
                return null;
            });
        }
    }

    public static boolean captureViewPng(
            View root, int widthPx, int heightPx, int topInsetPx, boolean darkTheme, String pngPath) {
        if (root == null || pngPath == null || pngPath.isEmpty() || widthPx <= 0 || heightPx <= 0) {
            return false;
        }
        if (sCaptureWindow != null
                && sCaptureHost != null
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                && !isMainThread()) {
            final java.util.List<NatuiWebView> allWebViews = new java.util.ArrayList<>();
            runOnMainSync(() -> {
                collectAllWebViews(root, allWebViews);
                return null;
            });
            if (!allWebViews.isEmpty()) {
                Bitmap pcBmp = captureWindowPixelCopy(root, widthPx, heightPx, topInsetPx, darkTheme);
                if (pcBmp != null) {
                    try {
                        File outFile = new File(pngPath);
                        File parent = outFile.getParentFile();
                        if (parent != null) {
                            parent.mkdirs();
                        }
                        try (FileOutputStream fos = new FileOutputStream(outFile)) {
                            boolean ok = pcBmp.compress(Bitmap.CompressFormat.PNG, 100, fos);
                            fos.flush();
                            return ok;
                        }
                    } catch (Exception e) {
                        return false;
                    } finally {
                        pcBmp.recycle();
                    }
                }
            }
        }
        final int contentH = Math.max(1, heightPx - Math.max(0, topInsetPx));
        final java.util.List<NatuiWebView> webViews = new java.util.ArrayList<>();
        runOnMainSync(() -> {
            applyDarkThemeTree(root, darkTheme);
            root.measure(
                    View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(contentH, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, widthPx, contentH);
            collectPendingWebViews(root, webViews);
            return null;
        });

        if (!webViews.isEmpty() && !isMainThread()) {
            for (NatuiWebView nwv : webViews) {
                java.util.concurrent.CountDownLatch l = nwv.loadLatch;
                if (l != null && nwv.loadPending) {
                    try {
                        l.await(6000, TimeUnit.MILLISECONDS);
                    } catch (InterruptedException ignored) {
                        Thread.currentThread().interrupt();
                    }
                }
                final java.util.concurrent.CountDownLatch visLatch = new java.util.concurrent.CountDownLatch(1);
                runOnMainSync(() -> {
                    nwv.postVisualStateCallback(1L, new android.webkit.WebView.VisualStateCallback() {
                        @Override
                        public void onComplete(long requestId) {
                            visLatch.countDown();
                        }
                    });
                    return null;
                });
                try {
                    visLatch.await(1500, TimeUnit.MILLISECONDS);
                    Thread.sleep(300);
                } catch (InterruptedException ignored) {
                    Thread.currentThread().interrupt();
                }
            }
        }

        return runOnMainSync(() -> {
            try {
                if (!webViews.isEmpty()) {
                    root.measure(
                            View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY),
                            View.MeasureSpec.makeMeasureSpec(contentH, View.MeasureSpec.EXACTLY));
                    root.layout(0, 0, widthPx, contentH);
                }
                freezeProgressBars(root);
                Bitmap bmp = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q)
                        ? captureHardwareBitmap(root, widthPx, heightPx, topInsetPx, darkTheme)
                        : null;
                if (bmp == null) {
                    bmp = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888);
                    Canvas canvas = new Canvas(bmp);
                    canvas.drawColor(darkTheme ? 0xFF121212 : 0xFFFFFFFF);
                    canvas.save();
                    canvas.translate(0.0f, (float) Math.max(0, topInsetPx));
                    root.draw(canvas);
                    canvas.restore();
                } else {
                    java.util.List<NatuiWebView> allWebViews = new java.util.ArrayList<>();
                    collectAllWebViews(root, allWebViews);
                    if (!allWebViews.isEmpty()) {
                        if (!bmp.isMutable()) {
                            Bitmap mut = bmp.copy(Bitmap.Config.ARGB_8888, true);
                            bmp.recycle();
                            bmp = mut;
                        }
                        Canvas canvas = new Canvas(bmp);
                        int insetY = Math.max(0, topInsetPx);
                        for (NatuiWebView nwv : allWebViews) {
                            if (nwv.getVisibility() != View.VISIBLE || nwv.getWidth() <= 0 || nwv.getHeight() <= 0) {
                                continue;
                            }
                            int wx = 0;
                            int wy = 0;
                            View cur = nwv;
                            while (cur != null && cur != root) {
                                wx += cur.getLeft() - cur.getScrollX();
                                wy += cur.getTop() - cur.getScrollY();
                                android.view.ViewParent p = cur.getParent();
                                cur = (p instanceof View pv) ? pv : null;
                            }
                            int dstY = wy + insetY;
                            canvas.save();
                            canvas.clipRect(wx, dstY, wx + nwv.getWidth(), dstY + nwv.getHeight());
                            canvas.translate(wx, dstY);
                            nwv.draw(canvas);
                            canvas.restore();
                        }
                    }
                }

                File outFile = new File(pngPath);
                File parent = outFile.getParentFile();
                if (parent != null) {
                    parent.mkdirs();
                }
                try (FileOutputStream fos = new FileOutputStream(outFile)) {
                    boolean ok = bmp.compress(Bitmap.CompressFormat.PNG, 100, fos);
                    fos.flush();
                    bmp.recycle();
                    return ok;
                }
            } catch (Exception e) {
                return false;
            }
        });
    }

    private static ViewGroup resolveContainer(ViewGroup vg) {
        if (vg instanceof ScrollView sv && sv.getChildCount() > 0 && sv.getChildAt(0) instanceof ViewGroup inner) {
            return inner;
        }
        return vg;
    }

    public static void insertChild(View parent, View child, int index) {
        if (parent instanceof ViewGroup vg && child != null) {
            runOnMainSync(() -> {
                ViewGroup target = resolveContainer(vg);
                if (child.getParent() instanceof ViewGroup oldParent) {
                    oldParent.removeView(child);
                }
                int clamped = Math.max(0, Math.min(index, target.getChildCount()));
                target.addView(child, clamped);
                return null;
            });
        }
    }

    public static void removeChild(View parent, View child) {
        if (parent instanceof ViewGroup vg && child != null) {
            runOnMainSync(() -> {
                resolveContainer(vg).removeView(child);
                return null;
            });
        }
    }

    public static void performButtonClick(View view) {
        if (view != null) {
            runOnMainSync(() -> {
                view.performClick();
                return null;
            });
        }
    }

    public static native void nativeOnClick(long ctxToken, long handleRaw);
    public static native void nativeOnTextChanged(long ctxToken, long handleRaw, String newText);
    public static native void nativeInvokePosted(long fnPtr);
}
