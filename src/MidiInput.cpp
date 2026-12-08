#include "MidiInput.h"

#include "RtMidi.h"

#include <exception>
#include <mutex>
#include <utility>

namespace {

constexpr std::size_t kMidiQueueCap = 512;

struct MidiInputState {
    std::mutex mutex;
    std::vector<MidiEvent> queue;
    std::string lastError;
    bool failed = false;
};

void OnMidiError(RtMidiError::Type type, const std::string& text, void* user) {
    if (type == RtMidiError::WARNING || type == RtMidiError::DEBUG_WARNING || user == nullptr)
        return;
    auto* state = static_cast<MidiInputState*>(user);
    std::lock_guard<std::mutex> lock(state->mutex);
    state->failed = true;
    state->lastError = text;
}

void OnMidiMessage(double, std::vector<unsigned char>* message, void* user) {
    if (message == nullptr || user == nullptr || message->empty())
        return;
    const std::optional<MidiEvent> parsed = ParseMidiBytes(message->data(), static_cast<int>(message->size()));
    if (!parsed.has_value())
        return;
    auto* state = static_cast<MidiInputState*>(user);
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->queue.size() >= kMidiQueueCap)
        state->queue.erase(state->queue.begin());
    state->queue.push_back(*parsed);
}

} // namespace

struct MidiInput::Impl {
    std::unique_ptr<RtMidiIn> in;
    MidiInputState state;
    std::string openName;
};

MidiInput::MidiInput() : m_impl(std::make_unique<Impl>()) {}

MidiInput::~MidiInput() {
    try {
        Close();
    } catch (...) {
    }
}

std::vector<std::string> MidiInput::PortNames() {
    std::vector<std::string> names;
    try {
        RtMidiIn probe(RtMidi::UNSPECIFIED, "RaymarchVibe List", 0);
        const unsigned int count = probe.getPortCount();
        names.reserve(count);
        for (unsigned int index = 0; index < count; ++index)
            names.push_back(probe.getPortName(index));
    } catch (const RtMidiError& error) {
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.lastError = error.getMessage();
    } catch (const std::exception& error) {
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.lastError = error.what();
    }
    return names;
}

bool MidiInput::Open(const std::string& name) {
    if (name.empty()) {
        Close();
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.lastError = "MIDI port name is empty";
        return false;
    }
    if ((m_impl->openName == name || StripMidiPortAddress(m_impl->openName) == StripMidiPortAddress(name)) && IsOpen())
        return true;

    Close();
    std::unique_ptr<RtMidiIn> in;
    std::string openedName;
    try {
        in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, "RaymarchVibe", 0);
        in->setErrorCallback(&OnMidiError, &m_impl->state);
        in->ignoreTypes(true, true, true);
        const unsigned int count = in->getPortCount();
        int found = -1;
        for (unsigned int index = 0; index < count; ++index) {
            if (in->getPortName(index) == name) {
                found = static_cast<int>(index);
                break;
            }
        }
        // ALSA names end in the client and port number, which can change after a replug.
        // A saved name then still finds its port when only that number differs. A second
        // port with the same name (Private and Master differ in name, so they do not clash)
        // would take the first match.
        if (found < 0) {
            const std::string wanted = StripMidiPortAddress(name);
            for (unsigned int index = 0; index < count; ++index) {
                if (StripMidiPortAddress(in->getPortName(index)) == wanted) {
                    found = static_cast<int>(index);
                    openedName = in->getPortName(index);
                    break;
                }
            }
        } else {
            openedName = name;
        }
        if (found < 0) {
            std::lock_guard<std::mutex> lock(m_impl->state.mutex);
            m_impl->state.lastError = "MIDI port not found: " + name;
            return false;
        }
        in->setCallback(&OnMidiMessage, &m_impl->state);
        in->openPort(static_cast<unsigned int>(found), "RaymarchVibe In");
    } catch (const RtMidiError& error) {
        if (in) {
            try {
                in->cancelCallback();
                in->closePort();
            } catch (...) {
            }
        }
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.lastError = error.getMessage();
        m_impl->state.failed = false;
        return false;
    } catch (const std::exception& error) {
        if (in) {
            try {
                in->cancelCallback();
                in->closePort();
            } catch (...) {
            }
        }
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.lastError = error.what();
        m_impl->state.failed = false;
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_impl->state.mutex);
        m_impl->state.failed = false;
        m_impl->state.lastError.clear();
        m_impl->state.queue.clear();
    }
    m_impl->in = std::move(in);
    m_impl->openName = openedName;
    return true;
}

void MidiInput::Close() {
    if (!m_impl->in)
        return;
    try {
        m_impl->in->closePort();
    } catch (...) {
    }
    try {
        m_impl->in->cancelCallback();
    } catch (...) {
    }
    m_impl->in.reset();
    m_impl->openName.clear();
    std::lock_guard<std::mutex> lock(m_impl->state.mutex);
    m_impl->state.queue.clear();
    m_impl->state.failed = false;
}

bool MidiInput::IsOpen() const {
    return m_impl->in != nullptr && m_impl->in->isPortOpen();
}

const std::string& MidiInput::OpenName() const {
    return m_impl->openName;
}

std::string MidiInput::LastError() const {
    std::lock_guard<std::mutex> lock(m_impl->state.mutex);
    return m_impl->state.lastError;
}

bool MidiInput::TakeError(std::string& error) {
    std::lock_guard<std::mutex> lock(m_impl->state.mutex);
    if (!m_impl->state.failed)
        return false;
    error = m_impl->state.lastError;
    m_impl->state.failed = false;
    return true;
}

std::vector<MidiEvent> MidiInput::Drain() {
    std::lock_guard<std::mutex> lock(m_impl->state.mutex);
    std::vector<MidiEvent> out;
    out.swap(m_impl->state.queue);
    return out;
}
