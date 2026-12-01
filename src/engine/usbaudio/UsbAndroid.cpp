#include "engine/usbaudio/UsbAndroid.h"

// Compiled without the precompiled header (CMakeLists.txt): JUCE's JNI helpers have to be asked
// for before juce_core.h is first included.
#if defined(__ANDROID__)
 #define JUCE_CORE_INCLUDE_JNI_HELPERS 1
 #include <juce_core/juce_core.h>
#endif

#include <cstdlib>
#include <sstream>

namespace livedaw::usbaudio::androidusb
{
#if defined(__ANDROID__)
namespace
{
bool threw (JNIEnv* env)
{
    if (! env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

/** org.sidecar.usb.UsbAudio, through the app's class loader: a thread's own finds only Android's classes. */
jclass helper (JNIEnv* env)
{
    static const juce::GlobalRefImpl<jclass> cls = [env]
    {
        const auto context = juce::getAppContext();
        if (context.get() == nullptr)
            return juce::GlobalRefImpl<jclass>();
        const juce::LocalRef<jclass> contextClass { env->GetObjectClass (context.get()) };
        const juce::LocalRef<jobject> loader { env->CallObjectMethod (context.get(),
                                                                      env->GetMethodID (contextClass.get(), "getClassLoader", "()Ljava/lang/ClassLoader;")) };
        if (threw (env) || loader.get() == nullptr)
            return juce::GlobalRefImpl<jclass>();
        const juce::LocalRef<jclass> loaderClass { env->FindClass ("java/lang/ClassLoader") };
        const auto loadClass = env->GetMethodID (loaderClass.get(), "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        const juce::LocalRef<jstring> name { env->NewStringUTF ("org.sidecar.usb.UsbAudio") };
        const juce::LocalRef<jclass> found { (jclass) env->CallObjectMethod (loader.get(), loadClass, name.get()) };
        if (threw (env) || found.get() == nullptr)
            return juce::GlobalRefImpl<jclass>();
        return juce::GlobalRefImpl<jclass> (found);
    }();
    return cls.get();
}

jmethodID method (JNIEnv* env, jclass cls, const char* name, const char* signature)
{
    const auto m = env->GetStaticMethodID (cls, name, signature);
    return threw (env) ? nullptr : m;
}

std::string text (JNIEnv* env, jstring s)
{
    if (s == nullptr)
        return {};
    const char* chars = env->GetStringUTFChars (s, nullptr);
    std::string out = chars != nullptr ? chars : "";
    if (chars != nullptr)
        env->ReleaseStringUTFChars (s, chars);
    return out;
}
} // namespace

bool available()
{
    auto* env = juce::getEnv();
    return env != nullptr && helper (env) != nullptr;
}

std::vector<DeviceEntry> listDevices()
{
    std::vector<DeviceEntry> devices;
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "listDevices", "(Landroid/content/Context;)Ljava/lang/String;") : nullptr;
    if (m == nullptr)
        return devices;
    const auto context = juce::getAppContext();
    const juce::LocalRef<jstring> list { (jstring) env->CallStaticObjectMethod (cls, m, context.get()) };
    if (threw (env))
        return devices;

    // One line a device: name, vendor, product, permitted, maker, product name; tab-separated.
    std::istringstream lines (text (env, list.get()));
    for (std::string line; std::getline (lines, line);)
    {
        std::vector<std::string> fields;
        std::istringstream cells (line);
        for (std::string cell; std::getline (cells, cell, '\t');)
            fields.push_back (cell);
        if (fields.size() < 4)
            continue;
        DeviceEntry d;
        d.name = fields[0];
        d.vendorId = std::atoi (fields[1].c_str());
        d.productId = std::atoi (fields[2].c_str());
        d.permitted = fields[3] == "1";
        d.maker = fields.size() > 4 ? fields[4] : std::string();
        d.product = fields.size() > 5 ? fields[5] : std::string();
        devices.push_back (std::move (d));
    }
    return devices;
}

void requestPermission (const std::string& name)
{
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "requestPermission", "(Landroid/content/Context;Ljava/lang/String;)V") : nullptr;
    if (m == nullptr)
        return;
    const auto context = juce::getAppContext();
    const juce::LocalRef<jstring> n { env->NewStringUTF (name.c_str()) };
    env->CallStaticVoidMethod (cls, m, context.get(), n.get());
    threw (env);
}

int open (const std::string& name)
{
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "open", "(Landroid/content/Context;Ljava/lang/String;)I") : nullptr;
    if (m == nullptr)
        return -1;
    const auto context = juce::getAppContext();
    const juce::LocalRef<jstring> n { env->NewStringUTF (name.c_str()) };
    const int fd = env->CallStaticIntMethod (cls, m, context.get(), n.get());
    return threw (env) ? -1 : fd;
}

std::vector<uint8_t> rawDescriptors (const std::string& name)
{
    std::vector<uint8_t> bytes;
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "rawDescriptors", "(Ljava/lang/String;)[B") : nullptr;
    if (m == nullptr)
        return bytes;
    const juce::LocalRef<jstring> n { env->NewStringUTF (name.c_str()) };
    const juce::LocalRef<jbyteArray> array { (jbyteArray) env->CallStaticObjectMethod (cls, m, n.get()) };
    if (threw (env) || array.get() == nullptr)
        return bytes;
    bytes.resize ((size_t) env->GetArrayLength (array.get()));
    if (! bytes.empty())
        env->GetByteArrayRegion (array.get(), 0, (jsize) bytes.size(), reinterpret_cast<jbyte*> (bytes.data()));
    return bytes;
}

void close (const std::string& name)
{
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "close", "(Ljava/lang/String;)V") : nullptr;
    if (m == nullptr)
        return;
    const juce::LocalRef<jstring> n { env->NewStringUTF (name.c_str()) };
    env->CallStaticVoidMethod (cls, m, n.get());
    threw (env);
}

int builtInSpeaker()
{
    auto* env = juce::getEnv();
    auto* cls = env != nullptr ? helper (env) : nullptr;
    const auto m = cls != nullptr ? method (env, cls, "builtInSpeaker", "(Landroid/content/Context;)I") : nullptr;
    if (m == nullptr)
        return 0;
    const auto context = juce::getAppContext();
    const int id = env->CallStaticIntMethod (cls, m, context.get());
    return threw (env) ? 0 : id;
}
#else
bool available() { return false; }
std::vector<DeviceEntry> listDevices() { return {}; }
void requestPermission (const std::string&) {}
int open (const std::string&) { return -1; }
int builtInSpeaker() { return 0; }
std::vector<uint8_t> rawDescriptors (const std::string&) { return {}; }
void close (const std::string&) {}
#endif
} // namespace livedaw::usbaudio::androidusb
