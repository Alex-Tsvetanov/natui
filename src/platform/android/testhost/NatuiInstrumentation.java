package dev.natui.testhost;

import android.app.Activity;
import android.app.Instrumentation;
import android.os.Bundle;
import dev.natui.NatuiBridge;
import java.io.File;

public final class NatuiInstrumentation extends Instrumentation {
    private String mFilter = "*";
    private String mParityOut = "";
    private String mParityAssets = "";
    private String mParityPages = "";

    @Override
    public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        if (arguments != null) {
            String f = arguments.getString("gtest_filter");
            if (f != null && !f.isEmpty()) {
                mFilter = f;
            }
            String po = arguments.getString("parity_out");
            if (po != null && !po.isEmpty()) {
                mParityOut = po;
            }
            String pa = arguments.getString("parity_assets");
            if (pa != null && !pa.isEmpty()) {
                mParityAssets = pa;
            }
            String pp = arguments.getString("parity_pages");
            if (pp != null && !pp.isEmpty()) {
                mParityPages = pp;
            }
        }
        start();
    }

    @Override
    public void onStart() {
        super.onStart();
        NatuiBridge.setContext(getTargetContext());
        System.loadLibrary("natui_tests");

        String summary;
        if (!mParityOut.isEmpty()) {
            String outDir = mParityOut;
            if ("external_files".equals(mParityOut)) {
                File dir = getTargetContext().getExternalFilesDir("parity");
                outDir = dir != null ? dir.getAbsolutePath() : "";
            }
            android.content.Intent intent =
                    new android.content.Intent(getTargetContext(), NatuiParityActivity.class);
            intent.addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK);
            NatuiParityActivity parityActivity = (NatuiParityActivity) startActivitySync(intent);
            waitForIdleSync();
            NatuiBridge.setCaptureWindow(parityActivity.getWindow(), parityActivity.getHostRoot());
            try {
                summary = nativeRunParity(outDir, mParityAssets, mParityPages, mFilter);
            } finally {
                NatuiBridge.setCaptureWindow(null, null);
                runOnMainSync(parityActivity::finish);
            }
        } else {
            summary = nativeRunTests(mFilter);
        }
        Bundle results = new Bundle();
        results.putString(Instrumentation.REPORT_KEY_STREAMRESULT, summary + "\n");
        boolean ok = summary != null && summary.contains("OK (1 test)");
        finish(ok ? Activity.RESULT_OK : Activity.RESULT_CANCELED, results);
    }

    private static native String nativeRunTests(String filter);
    private static native String nativeRunParity(
            String outDir, String assetRoot, String pagesCsv, String filter);
}
