#pragma once

#include <jni.h>

namespace natui::android_detail
{
    [[nodiscard]] inline bool clear_if_exception(JNIEnv* env) noexcept
    {
        if (env != nullptr && env->ExceptionCheck() != JNI_FALSE)
        {
            env->ExceptionClear();
            return true;
        }
        return false;
    }

    class local_frame
    {
    public:
        explicit local_frame(JNIEnv* env, jint capacity = 16) noexcept : env_(env)
        {
            if (env_ != nullptr && env_->PushLocalFrame(capacity) != JNI_OK)
            {
                (void)clear_if_exception(env_);
                active_ = false;
            }
            else
            {
                active_ = (env_ != nullptr);
            }
        }

        ~local_frame()
        {
            if (active_ && env_ != nullptr)
            {
                (void)env_->PopLocalFrame(nullptr);
            }
        }

        local_frame(const local_frame&) = delete;
        local_frame& operator=(const local_frame&) = delete;
        local_frame(local_frame&&) = delete;
        local_frame& operator=(local_frame&&) = delete;

        [[nodiscard]] bool ok() const noexcept
        {
            return active_;
        }

    private:
        JNIEnv* env_{nullptr};
        bool active_{false};
    };

    class global_ref
    {
    public:
        global_ref() noexcept = default;
        global_ref(JNIEnv* env, jobject local) noexcept
        {
            if (env != nullptr && local != nullptr)
            {
                ref_ = env->NewGlobalRef(local);
            }
        }

        void reset(JNIEnv* env = nullptr) noexcept
        {
            if (ref_ != nullptr && env != nullptr)
            {
                env->DeleteGlobalRef(ref_);
            }
            ref_ = nullptr;
        }

        [[nodiscard]] jobject get() const noexcept
        {
            return ref_;
        }
        [[nodiscard]] bool valid() const noexcept
        {
            return ref_ != nullptr;
        }

    private:
        jobject ref_{nullptr};
    };
} // namespace natui::android_detail
