#pragma once

#include <cstdint>
#include <string>

// A direct Save is allowed only for a normal shader path. Shadertoy, generated, and untitled
// documents are not that path; Save As has to capture the node explicitly.
inline bool IsDirectShaderSavePath(const std::string& path) {
    if (path.empty())
        return false;
    if (path == "dynamic_source")
        return false;
    if (path.rfind("shadertoy://", 0) == 0)
        return false;
    if (path.rfind("Untitled", 0) == 0)
        return false;
    return true;
}

// Binds the shader editor to one node and remembers file-dialog requests opened for that node.
// Completion uses the captured owner, not whichever node is selected when the dialog closes.
class EditorSession {
public:
    void BindShader(int nodeId, const std::string& path, const std::string& text);
    void NoteEditorText(const std::string& text);
    void NoteAddedNode(int newNodeId);
    void ReplaceFromDisk(const std::string& text);
    void NoteSaved(const std::string& path, const std::string& text);
    void ClearForEmptyScene();
    void NoteNodeRemoved(int nodeId);
    void CancelRequests(const std::string& why);

    int BoundNodeId() const { return m_nodeId; }
    uint64_t Revision() const { return m_revision; }
    bool Dirty() const { return m_dirty; }
    bool BindingCertain() const { return m_certain; }
    const std::string& BoundPath() const { return m_path; }
    const std::string& Text() const { return m_text; }
    const std::string& LastExplanation() const { return m_explanation; }

    struct SaveDecision {
        bool allow = false;
        std::string path;
        std::string error;
    };
    SaveDecision DecideDirectSave() const;

    bool OpenSaveAs(uint64_t sceneEpoch, std::string& error);
    void OpenLoadTexture(int nodeId, int pin, uint64_t sceneEpoch);

    struct Result {
        enum class Action { Cancelled, SaveAs, AttachTexture };
        Action action = Action::Cancelled;
        int nodeId = -1;
        int pin = -1;
        std::string path;
        std::string explanation;
    };

    Result CompleteSaveAs(uint64_t sceneEpoch, bool ownerAlive, const std::string& chosenPath);
    Result CompleteTexture(uint64_t sceneEpoch, bool ownerAlive, const std::string& chosenPath);
    void CancelActive(const std::string& why);

    enum class HotReload { Ignore, Apply, Ask };
    HotReload DecideHotReload(int nodeId, bool diskChanged) const;

    bool RequestOpen() const { return m_requestOpen; }
    int RequestNodeId() const { return m_requestNodeId; }

private:
    enum class RequestKind { None, SaveAs, LoadTexture };

    Result CancelResult(const std::string& why);

    int m_nodeId = -1;
    std::string m_path;
    std::string m_text;
    bool m_certain = false;
    bool m_dirty = false;
    uint64_t m_revision = 1;

    bool m_requestOpen = false;
    RequestKind m_requestKind = RequestKind::None;
    int m_requestNodeId = -1;
    int m_requestPin = -1;
    uint64_t m_requestRevision = 0;
    uint64_t m_requestEpoch = 0;
    std::string m_explanation;
};

// ShaderEffect opens the texture dialog. Main installs the opener so the request records the
// node and the scene epoch without the widget reading the current selection on completion.
void SetPendingTextureOpener(void (*opener)(int nodeId, int pin));
void NotifyTextureDialogOpened(int nodeId, int pin);
