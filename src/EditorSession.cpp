#include "EditorSession.h"

namespace {

void (*g_textureOpener)(int, int) = nullptr;

} // namespace

void SetPendingTextureOpener(void (*opener)(int nodeId, int pin)) {
    g_textureOpener = opener;
}

void NotifyTextureDialogOpened(int nodeId, int pin) {
    if (g_textureOpener != nullptr)
        g_textureOpener(nodeId, pin);
}

void EditorSession::BindShader(int nodeId, const std::string& path, const std::string& text) {
    if (nodeId != m_nodeId)
        m_revision += 1;
    m_nodeId = nodeId;
    m_path = path;
    m_text = text;
    m_certain = IsDirectShaderSavePath(path);
    m_dirty = false;
}

void EditorSession::NoteEditorText(const std::string& text) {
    if (text != m_text)
        m_dirty = true;
    m_text = text;
}

void EditorSession::NoteAddedNode(int /*newNodeId*/) {
    // Choose Shader File adds a node beside the document. It must not retarget or rewrite it.
}

void EditorSession::ReplaceFromDisk(const std::string& text) {
    m_revision += 1;
    m_text = text;
    m_dirty = false;
}

void EditorSession::NoteSaved(const std::string& path, const std::string& text) {
    m_path = path;
    m_text = text;
    m_certain = IsDirectShaderSavePath(path);
    m_dirty = false;
}

void EditorSession::ClearForEmptyScene() {
    m_revision += 1;
    m_nodeId = -1;
    m_path.clear();
    m_text.clear();
    m_certain = false;
    m_dirty = false;
    CancelRequests("Scene was replaced.");
}

void EditorSession::NoteNodeRemoved(int nodeId) {
    if (m_nodeId == nodeId) {
        m_revision += 1;
        m_nodeId = -1;
        m_certain = false;
        m_path.clear();
    }
    if (m_requestOpen && m_requestNodeId == nodeId)
        CancelActive("The node this request was opened for was deleted.");
}

void EditorSession::CancelRequests(const std::string& why) {
    if (m_requestOpen)
        CancelActive(why);
    else
        m_explanation = why;
}

EditorSession::SaveDecision EditorSession::DecideDirectSave() const {
    SaveDecision decision;
    if (m_nodeId < 0 || !m_certain || !IsDirectShaderSavePath(m_path)) {
        decision.allow = false;
        decision.error = "Save refused: the editor is not bound to a shader file.";
        return decision;
    }
    decision.allow = true;
    decision.path = m_path;
    return decision;
}

bool EditorSession::OpenSaveAs(uint64_t sceneEpoch, std::string& error) {
    if (m_nodeId < 0) {
        error = "Save As refused: no shader document is bound.";
        m_explanation = error;
        return false;
    }
    m_requestOpen = true;
    m_requestKind = RequestKind::SaveAs;
    m_requestNodeId = m_nodeId;
    m_requestPin = -1;
    m_requestRevision = m_revision;
    m_requestEpoch = sceneEpoch;
    m_explanation.clear();
    error.clear();
    return true;
}

void EditorSession::OpenLoadTexture(int nodeId, int pin, uint64_t sceneEpoch) {
    m_requestOpen = true;
    m_requestKind = RequestKind::LoadTexture;
    m_requestNodeId = nodeId;
    m_requestPin = pin;
    m_requestRevision = m_revision;
    m_requestEpoch = sceneEpoch;
    m_explanation.clear();
}

EditorSession::Result EditorSession::CancelResult(const std::string& why) {
    m_requestOpen = false;
    m_requestKind = RequestKind::None;
    m_explanation = why;
    Result result;
    result.action = Result::Action::Cancelled;
    result.explanation = why;
    return result;
}

EditorSession::Result EditorSession::CompleteSaveAs(uint64_t sceneEpoch, bool ownerAlive, const std::string& chosenPath) {
    if (!m_requestOpen || m_requestKind != RequestKind::SaveAs)
        return CancelResult("Save As is no longer valid, so nothing was written.");
    if (sceneEpoch != m_requestEpoch)
        return CancelResult("The scene changed, so this Save As was cancelled.");
    if (!ownerAlive)
        return CancelResult("The shader this Save As was opened for is gone, so nothing was written.");
    if (m_requestRevision != m_revision)
        return CancelResult("The editor changed documents, so this Save As was cancelled.");

    Result result;
    result.action = Result::Action::SaveAs;
    result.nodeId = m_requestNodeId;
    result.path = chosenPath;
    m_requestOpen = false;
    m_requestKind = RequestKind::None;
    m_explanation.clear();
    return result;
}

EditorSession::Result EditorSession::CompleteTexture(uint64_t sceneEpoch, bool ownerAlive, const std::string& chosenPath) {
    if (!m_requestOpen || m_requestKind != RequestKind::LoadTexture)
        return CancelResult("The texture request is no longer valid, so nothing was connected.");
    if (sceneEpoch != m_requestEpoch)
        return CancelResult("The scene changed, so the texture request was cancelled.");
    if (!ownerAlive)
        return CancelResult("The node this texture request was opened for is gone, so nothing was connected.");
    if (m_requestRevision != m_revision)
        return CancelResult("The editor changed documents, so the texture request was cancelled.");

    Result result;
    result.action = Result::Action::AttachTexture;
    result.nodeId = m_requestNodeId;
    result.pin = m_requestPin;
    result.path = chosenPath;
    m_requestOpen = false;
    m_requestKind = RequestKind::None;
    m_explanation.clear();
    return result;
}

void EditorSession::CancelActive(const std::string& why) {
    m_requestOpen = false;
    m_requestKind = RequestKind::None;
    m_explanation = why;
}

EditorSession::HotReload EditorSession::DecideHotReload(int nodeId, bool diskChanged) const {
    if (!diskChanged)
        return HotReload::Ignore;
    if (nodeId == m_nodeId && m_dirty)
        return HotReload::Ask;
    return HotReload::Apply;
}
