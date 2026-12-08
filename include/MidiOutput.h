#pragma once

// MIDI output port for controller LEDs. RtMidi stays in the .cpp.
// Built only when ALSA was found (RAYMARCHVIBE_HAS_MIDI). Silent when there is no port.

#include "MidiMap.h"

#include <memory>
#include <string>
#include <vector>

class MidiOutput {
public:
    MidiOutput();
    ~MidiOutput();

    MidiOutput(const MidiOutput&) = delete;
    MidiOutput& operator=(const MidiOutput&) = delete;

    // Opens the output port that belongs to the same device as this input port name:
    // an exact name match, else a match with the ALSA client:port number dropped.
    // False, and nothing open, when the device has no output.
    bool OpenMatching(const std::string& inputPortName);
    void Close();
    bool IsOpen() const;
    const std::string& OpenName() const;

    void Send(const std::vector<MidiLedMessage>& messages);
    // Raw 3-byte message, for the LED test row.
    void SendRaw(const unsigned char* bytes, int size);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
