#include "MidiOutput.h"

#include "RtMidi.h"

#include <exception>

struct MidiOutput::Impl {
    std::unique_ptr<RtMidiOut> out;
    std::string openName;
};

namespace {

// RtMidi prints a warning to stderr for a port with no output. LED feedback is optional, so say nothing.
void QuietError(RtMidiError::Type, const std::string&, void*) {}

} // namespace

MidiOutput::MidiOutput() : m_impl(std::make_unique<Impl>()) {}

MidiOutput::~MidiOutput() {
    try {
        Close();
    } catch (...) {
    }
}

bool MidiOutput::OpenMatching(const std::string& inputPortName) {
    Close();
    if (inputPortName.empty())
        return false;
    std::unique_ptr<RtMidiOut> out;
    try {
        out = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, "RaymarchVibe LEDs");
        out->setErrorCallback(&QuietError, nullptr);
        const unsigned int count = out->getPortCount();
        int found = -1;
        for (unsigned int index = 0; index < count; ++index) {
            if (out->getPortName(index) == inputPortName) {
                found = static_cast<int>(index);
                break;
            }
        }
        if (found < 0) {
            const std::string wanted = StripMidiPortAddress(inputPortName);
            for (unsigned int index = 0; index < count; ++index) {
                if (StripMidiPortAddress(out->getPortName(index)) == wanted) {
                    found = static_cast<int>(index);
                    break;
                }
            }
        }
        if (found < 0)
            return false;
        out->openPort(static_cast<unsigned int>(found), "RaymarchVibe LED Out");
        m_impl->openName = out->getPortName(static_cast<unsigned int>(found));
    } catch (const std::exception&) {
        return false;
    } catch (...) {
        return false;
    }
    if (!out->isPortOpen())
        return false;
    m_impl->out = std::move(out);
    return true;
}

void MidiOutput::Close() {
    if (!m_impl->out)
        return;
    try {
        m_impl->out->closePort();
    } catch (...) {
    }
    m_impl->out.reset();
    m_impl->openName.clear();
}

bool MidiOutput::IsOpen() const {
    return m_impl->out != nullptr && m_impl->out->isPortOpen();
}

const std::string& MidiOutput::OpenName() const {
    return m_impl->openName;
}

void MidiOutput::Send(const std::vector<MidiLedMessage>& messages) {
    for (const MidiLedMessage& message : messages) {
        const std::array<unsigned char, 3> bytes = MidiLedBytes(message);
        SendRaw(bytes.data(), MidiLedByteCount(message));
    }
}

void MidiOutput::SendRaw(const unsigned char* bytes, int size) {
    if (!m_impl->out || bytes == nullptr || size <= 0)
        return;
    try {
        std::vector<unsigned char> data(bytes, bytes + size);
        m_impl->out->sendMessage(&data);
    } catch (...) {
    }
}
