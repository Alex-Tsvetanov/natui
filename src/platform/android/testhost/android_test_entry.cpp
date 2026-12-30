#include <gtest/gtest.h>
#include <jni.h>

#include <array>
#include <string>

namespace natui::tests
{
    void set_android_test_jvm(JavaVM* vm) noexcept;
}

extern "C" JNIEXPORT jstring JNICALL Java_dev_natui_testhost_NatuiInstrumentation_nativeRunTests(
    JNIEnv* env, jclass cls, jstring jfilter)
{
    (void)cls;
    JavaVM* vm = nullptr;
    if (env != nullptr && env->GetJavaVM(&vm) == JNI_OK)
    {
        natui::tests::set_android_test_jvm(vm);
    }
    std::string filter = "*";
    if (jfilter != nullptr)
    {
        const char* const f = env->GetStringUTFChars(jfilter, nullptr);
        if (f != nullptr)
        {
            filter = f;
            env->ReleaseStringUTFChars(jfilter, f);
        }
    }

    int argc = 2;
    std::string arg0 = "natui_android_tests";
    std::string arg1 = "--gtest_filter=" + filter;
    std::array<char*, 2> argv{arg0.data(), arg1.data()};

    ::testing::InitGoogleTest(&argc, argv.data());
    const int rc = RUN_ALL_TESTS();
    const auto* const ut = ::testing::UnitTest::GetInstance();
    const int passed = (ut != nullptr) ? ut->successful_test_count() : 0;
    const int failed = (ut != nullptr) ? ut->failed_test_count() : 0;
    const int total = (ut != nullptr) ? ut->total_test_count() : 0;

    std::string report = "natui android instrumentation total=" + std::to_string(total) +
                         " passed=" + std::to_string(passed) + " failed=" + std::to_string(failed) + "\n";
    if (ut != nullptr && failed > 0)
    {
        for (int i = 0; i < ut->total_test_suite_count(); ++i)
        {
            const auto* const ts = ut->GetTestSuite(i);
            if (ts == nullptr)
            {
                continue;
            }
            for (int j = 0; j < ts->total_test_count(); ++j)
            {
                const auto* const ti = ts->GetTestInfo(j);
                if (ti != nullptr && ti->result() != nullptr && ti->result()->Failed())
                {
                    report += "FAILED: ";
                    report += ts->name();
                    report += ".";
                    report += ti->name();
                    report += "\n";
                    for (int k = 0; k < ti->result()->total_part_count(); ++k)
                    {
                        const auto& pr = ti->result()->GetTestPartResult(k);
                        if (pr.failed())
                        {
                            report += "  line ";
                            report += std::to_string(pr.line_number());
                            report += ": ";
                            report += (pr.summary() != nullptr ? pr.summary() : "");
                            report += "\n";
                        }
                    }
                }
            }
        }
    }
    if (rc == 0)
    {
        report += "OK (1 test)\n";
    }
    else
    {
        report += "natui android instrumentation FAILED (code=" + std::to_string(rc) + ")\n";
    }
    return env->NewStringUTF(report.c_str());
}
