#pragma once

#include <stdint.h>
#include <string>
#include <vector>

// MIDI out to one external device: CoreMIDI on the Mac (anything in Audio
// MIDI Setup, Bluetooth included), Android's MIDI service on the handheld
// (USB, and Bluetooth MIDI devices found with scanBluetooth()).
//
// The screen lists and opens devices; the audio thread sends, with a time
// for each message so notes leave when their sound would.
class MidiOut
{
  public:
    static MidiOut& get();

    // The devices that can be played to, by name (screen thread).
    std::vector<std::string> devices();
    // Android: looks for Bluetooth MIDI devices for about 10 seconds; the
    // ones found join devices(). Returns what to tell the player.
    std::string scanBluetooth();
    bool canScanBluetooth() const;

    // Opens a device by name ("" closes). Android opens in the background:
    // current() changes once it's open.
    void open(const std::string& name);
    std::string current() const;
    bool isOpen() const;
    // What kind a device from devices() is: "USB", "BT" (Bluetooth) or "".
    std::string kind(const std::string& name) const;
    // The open device's link: "connecting" while a Bluetooth link isn't up
    // yet, else "" (screen thread; asks the system, so not every frame).
    std::string linkStatus();
    // Why the open device went away, once ("" if it hasn't).
    std::string takeLost();

    // Audio thread: one message, at a time on the monotonic clock (0: now).
    // False if it couldn't go (the device's queue full, or it's opening).
    bool send(const uint8_t* bytes, int count, uint64_t atNs);
    // Messages lost since the device was opened (the player's backlog full:
    // refused ones wait there and go again).
    uint32_t dropped() const { return droppedCount; }
    uint32_t droppedCount = 0;
    static uint64_t nowNs();

    // The platform's state, kept out of this header.
    struct State;
    State* state = nullptr;
};
