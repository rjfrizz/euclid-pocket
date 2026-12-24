#include "midi.h"

#include <map>

#include <atomic>
#include <mutex>
#include <time.h>

MidiOut& MidiOut::get()
{
    static MidiOut m;
    return m;
}

#if defined(__APPLE__)
//------------------------------------------------------------------------------
// macOS: CoreMIDI

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>

#pragma clang diagnostic ignored "-Wdeprecated-declarations" // MIDISend: still the simple way

struct MidiOut::State
{
    MIDIClientRef client = 0;
    MIDIPortRef port = 0;
    std::atomic<MIDIEndpointRef> dest{0};
    std::string name;
    mach_timebase_info_data_t timebase{};
};

namespace
{
std::string endpointName(MIDIEndpointRef e)
{
    CFStringRef s = nullptr;
    if (MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &s) != noErr || !s)
        return "?";
    char buf[256];
    CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8);
    CFRelease(s);
    return buf;
}

MidiOut::State& macState(MidiOut& m)
{
    if (!m.state)
    {
        m.state = new MidiOut::State;
        mach_timebase_info(&m.state->timebase);
        MIDIClientCreate(CFSTR("EUCLID Pocket"), nullptr, nullptr, &m.state->client);
        MIDIOutputPortCreate(m.state->client, CFSTR("Out"), &m.state->port);
    }
    return *m.state;
}
} // namespace

std::vector<std::string> MidiOut::devices()
{
    macState(*this);
    std::vector<std::string> out;
    const ItemCount n = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < n; i++)
        out.push_back(endpointName(MIDIGetDestination(i)));
    return out;
}

bool MidiOut::canScanBluetooth() const { return false; }
std::string MidiOut::scanBluetooth() { return "Connect Bluetooth MIDI in Audio MIDI Setup"; }

void MidiOut::open(const std::string& name)
{
    droppedCount = 0;
    State& s = macState(*this);
    s.dest = 0;
    s.name.clear();
    if (name.empty())
        return;
    const ItemCount n = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < n; i++)
    {
        const MIDIEndpointRef e = MIDIGetDestination(i);
        if (endpointName(e) == name)
        {
            s.name = name;
            s.dest = e;
            return;
        }
    }
}

std::string MidiOut::current() const { return state ? state->name : ""; }
bool MidiOut::isOpen() const { return state && state->dest != 0; }

uint64_t MidiOut::nowNs() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

bool MidiOut::send(const uint8_t* bytes, int count, uint64_t atNs)
{
    if (!state || !state->dest)
        return false;
    // CLOCK_UPTIME_RAW is mach_absolute_time in nanoseconds.
    const MIDITimeStamp when = atNs ? atNs * state->timebase.denom / state->timebase.numer : 0;
    Byte buf[64];
    MIDIPacketList* list = reinterpret_cast<MIDIPacketList*>(buf);
    MIDIPacket* p = MIDIPacketListInit(list);
    p = MIDIPacketListAdd(list, sizeof(buf), p, when, count, bytes);
    return p && MIDISend(state->port, state->dest, list) == noErr;
}

std::string MidiOut::kind(const std::string&) const { return ""; }
std::string MidiOut::linkStatus() { return ""; }
std::string MidiOut::takeLost() { return ""; }

#elif defined(__ANDROID__)
//------------------------------------------------------------------------------
// Android: the MIDI service (PocketActivity lists, scans and opens devices),
// and AMidi to send from native code.

#include <SDL.h>
#include <amidi/AMidi.h>
#include <jni.h>
#include <unistd.h>

struct MidiOut::State
{
    std::mutex mutex; // open / close against send
    AMidiDevice* device = nullptr;
    AMidiInputPort* port = nullptr;
    std::string name;
    std::string lost;                          // why it went away (mutex)
    std::map<std::string, std::string> kinds;  // from devices()
};

namespace
{
MidiOut::State& androidState(MidiOut& m)
{
    if (!m.state)
        m.state = new MidiOut::State;
    return *m.state;
}

// PocketActivity's static methods, through SDL's JNI environment. The
// class comes from the activity: FindClass on this thread can't see it.
jclass activityClass(JNIEnv* env)
{
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity)
        return nullptr;
    jclass c = env->GetObjectClass(activity);
    env->DeleteLocalRef(activity);
    return c;
}

std::string javaString(JNIEnv* env, jstring s)
{
    if (!s)
        return "";
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    env->ReleaseStringUTFChars(s, c);
    return out;
}

void closePort(MidiOut::State& s)
{
    std::lock_guard<std::mutex> g(s.mutex);
    if (s.port)
        AMidiInputPort_close(s.port);
    if (s.device)
        AMidiDevice_release(s.device);
    s.port = nullptr;
    s.device = nullptr;
    s.name.clear();
}
} // namespace

// Called by PocketActivity once a device it was asked to open is open (or
// failed: device null).
extern "C" JNIEXPORT void JNICALL Java_com_rjfrizz_euclidpocket_PocketActivity_nativeMidiOpened(JNIEnv* env, jclass,
                                                                                                 jobject device,
                                                                                                 jstring name)
{
    MidiOut::State& s = androidState(MidiOut::get());
    closePort(s);
    if (!device)
        return;
    AMidiDevice* d = nullptr;
    if (AMidiDevice_fromJava(env, device, &d) != AMEDIA_OK || !d)
        return;
    AMidiInputPort* p = nullptr;
    if (AMidiInputPort_open(d, 0, &p) != AMEDIA_OK || !p)
    {
        AMidiDevice_release(d);
        return;
    }
    std::lock_guard<std::mutex> g(s.mutex);
    s.device = d;
    s.port = p;
    s.name = javaString(env, name);
}

// Called by PocketActivity when the open device goes away.
extern "C" JNIEXPORT void JNICALL Java_com_rjfrizz_euclidpocket_PocketActivity_nativeMidiLost(JNIEnv* env, jclass,
                                                                                               jstring why)
{
    MidiOut::State& s = androidState(MidiOut::get());
    closePort(s);
    std::lock_guard<std::mutex> g(s.mutex);
    s.lost = javaString(env, why);
}

std::string MidiOut::kind(const std::string& name) const
{
    if (!state)
        return "";
    std::lock_guard<std::mutex> g(state->mutex);
    const auto it = state->kinds.find(name);
    return it == state->kinds.end() ? "" : it->second;
}

std::string MidiOut::takeLost()
{
    if (!state)
        return "";
    std::lock_guard<std::mutex> g(state->mutex);
    std::string w;
    w.swap(state->lost);
    return w;
}

std::string MidiOut::linkStatus()
{
    if (!isOpen())
        return "";
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jclass c = env ? activityClass(env) : nullptr;
    if (!c)
        return "";
    jmethodID m = env->GetStaticMethodID(c, "midiLinkState", "()I");
    const int st = m ? env->CallStaticIntMethod(c, m) : 2;
    env->DeleteLocalRef(c);
    return st == 1 ? "connecting" : "";
}

std::vector<std::string> MidiOut::devices()
{
    std::vector<std::string> out;
    std::map<std::string, std::string> kinds;
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jclass c = env ? activityClass(env) : nullptr;
    if (!c)
        return out;
    jmethodID m = env->GetStaticMethodID(c, "midiDeviceNames", "()[Ljava/lang/String;");
    jobjectArray names = m ? static_cast<jobjectArray>(env->CallStaticObjectMethod(c, m)) : nullptr;
    if (names)
    {
        const jsize n = env->GetArrayLength(names);
        for (jsize i = 0; i < n; i++)
        {
            jstring s = static_cast<jstring>(env->GetObjectArrayElement(names, i));
            const std::string e = javaString(env, s);
            env->DeleteLocalRef(s);
            const size_t tab = e.find('\t');
            const std::string name = tab == std::string::npos ? e : e.substr(tab + 1);
            const char k = tab == std::string::npos ? 'V' : e[0];
            kinds[name] = k == 'U' ? "USB" : k == 'B' ? "BT" : "";
            out.push_back(name);
        }
        env->DeleteLocalRef(names);
    }
    env->DeleteLocalRef(c);
    {
        State& st = androidState(*this);
        std::lock_guard<std::mutex> g(st.mutex);
        st.kinds = kinds;
    }
    return out;
}

bool MidiOut::canScanBluetooth() const { return true; }

std::string MidiOut::scanBluetooth()
{
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jclass c = env ? activityClass(env) : nullptr;
    if (!c)
        return "No MIDI service";
    jmethodID m = env->GetStaticMethodID(c, "midiScan", "()Ljava/lang/String;");
    std::string said = m ? javaString(env, static_cast<jstring>(env->CallStaticObjectMethod(c, m))) : "";
    env->DeleteLocalRef(c);
    return said;
}

void MidiOut::open(const std::string& name)
{
    droppedCount = 0;
    State& s = androidState(*this);
    closePort(s);
    if (name.empty())
        return;
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jclass c = env ? activityClass(env) : nullptr;
    if (!c)
        return;
    jmethodID m = env->GetStaticMethodID(c, "midiOpen", "(Ljava/lang/String;)V");
    if (m)
    {
        jstring js = env->NewStringUTF(name.c_str());
        env->CallStaticVoidMethod(c, m, js);
        env->DeleteLocalRef(js);
    }
    env->DeleteLocalRef(c);
}

std::string MidiOut::current() const
{
    if (!state)
        return "";
    std::lock_guard<std::mutex> g(state->mutex);
    return state->name;
}

bool MidiOut::isOpen() const { return state && state->port; }

uint64_t MidiOut::nowNs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000000ull + t.tv_nsec;
}

bool MidiOut::send(const uint8_t* bytes, int count, uint64_t atNs)
{
    if (!state)
        return false;
    // Never wait on the audio thread: if the port's being opened or closed,
    // this message is dropped.
    std::unique_lock<std::mutex> g(state->mutex, std::try_to_lock);
    if (!g.owns_lock() || !state->port)
        return false;
    // Short (or an error): the MIDI service's queue is full, as when a
    // Bluetooth link can't keep up.
    const ssize_t n =
        AMidiInputPort_sendWithTimestamp(state->port, bytes, count, atNs ? static_cast<int64_t>(atNs) : 0);
    return n == count;
}

#else
//------------------------------------------------------------------------------
// Elsewhere: no MIDI out yet.

struct MidiOut::State
{
};

std::vector<std::string> MidiOut::devices() { return {}; }
bool MidiOut::canScanBluetooth() const { return false; }
std::string MidiOut::scanBluetooth() { return "No MIDI on this system"; }
void MidiOut::open(const std::string&) {}
std::string MidiOut::current() const { return ""; }
bool MidiOut::isOpen() const { return false; }
uint64_t MidiOut::nowNs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000000ull + t.tv_nsec;
}
bool MidiOut::send(const uint8_t*, int, uint64_t) { return false; }
std::string MidiOut::kind(const std::string&) const { return ""; }
std::string MidiOut::linkStatus() { return ""; }
std::string MidiOut::takeLost() { return ""; }

#endif
