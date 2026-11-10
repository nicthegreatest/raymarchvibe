#include "check.h"

#include "EditorSession.h"

#include <string>

namespace {

void ImportDoesNotRetargetTheDocument() {
    EditorSession session;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    const std::string textBefore = session.Text();
    const std::string pathBefore = session.BoundPath();
    const int boundBefore = session.BoundNodeId();
    session.NoteAddedNode(11);
    CHECK(session.Text() == textBefore);
    CHECK(session.BoundPath() == pathBefore);
    CHECK(session.BoundNodeId() == boundBefore);

    const EditorSession::SaveDecision decision = session.DecideDirectSave();
    CHECK(decision.allow);
    CHECK(decision.path == pathBefore);
    CHECK(session.Text() == "shader-a");
}

void UncertainBindingRefusesDirectSave() {
    EditorSession session;
    const EditorSession::SaveDecision unbound = session.DecideDirectSave();
    CHECK(!unbound.allow);
    CHECK(!unbound.error.empty());

    session.BindShader(3, "shadertoy://Ab12Cd", "toy");
    CHECK(!session.BindingCertain());
    CHECK(!session.DecideDirectSave().allow);

    session.BindShader(3, "dynamic_source", "generated");
    CHECK(!session.DecideDirectSave().allow);

    session.BindShader(3, "Untitled Shader", "draft");
    CHECK(!session.DecideDirectSave().allow);

    session.BindShader(3, "", "draft");
    CHECK(!session.DecideDirectSave().allow);

    session.BindShader(3, "shaders/a.frag", "shader-a");
    CHECK(session.DecideDirectSave().allow);
    CHECK(session.DecideDirectSave().path == "shaders/a.frag");
}

void SaveAsKeepsTheNodeItWasOpenedFor() {
    EditorSession session;
    const uint64_t epoch = 4;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    std::string openError;
    CHECK(session.OpenSaveAs(epoch, openError));
    CHECK(openError.empty());

    const int selectedNow = 20;
    session.BindShader(selectedNow, "shaders/b.frag", "shader-b");
    const EditorSession::Result result = session.CompleteSaveAs(epoch, true, "shaders/chosen.frag");
    CHECK(result.action == EditorSession::Result::Action::Cancelled);
    CHECK(!result.explanation.empty());
    CHECK(result.action != EditorSession::Result::Action::SaveAs);
    CHECK(session.Text() == "shader-b");

    std::string writtenPath;
    int writtenNode = -1;
    if (result.action == EditorSession::Result::Action::SaveAs) {
        writtenPath = result.path;
        writtenNode = result.nodeId;
    }
    CHECK(writtenPath.empty());
    CHECK(writtenNode != selectedNow);
}

void SaveAsWithoutRebindTargetsTheCapturedNode() {
    EditorSession session;
    const uint64_t epoch = 4;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    std::string openError;
    CHECK(session.OpenSaveAs(epoch, openError));
    const int selectedNow = 99;
    const EditorSession::Result result = session.CompleteSaveAs(epoch, true, "shaders/chosen.frag");
    CHECK(result.action == EditorSession::Result::Action::SaveAs);
    CHECK(result.nodeId == 10);
    CHECK(result.nodeId != selectedNow);
    CHECK(result.path == "shaders/chosen.frag");
}

void TextureRequestCannotMoveOntoAnotherNode() {
    EditorSession session;
    const uint64_t epoch = 4;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    session.OpenLoadTexture(10, 2, epoch);
    const int selectedNow = 20;
    session.BindShader(selectedNow, "shaders/b.frag", "shader-b");
    const EditorSession::Result result = session.CompleteTexture(epoch, true, "textures/photo.png");
    CHECK(result.action == EditorSession::Result::Action::Cancelled);
    CHECK(!result.explanation.empty());

    int attached = -1;
    if (result.action == EditorSession::Result::Action::AttachTexture)
        attached = result.nodeId;
    CHECK(attached != selectedNow);
    CHECK(session.Text() == "shader-b");
}

void TextureRequestIgnoresALaterSelection() {
    EditorSession session;
    const uint64_t epoch = 4;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    session.OpenLoadTexture(10, 1, epoch);
    const int selectedNow = 77;
    const EditorSession::Result result = session.CompleteTexture(epoch, true, "textures/photo.png");
    CHECK(result.action == EditorSession::Result::Action::AttachTexture);
    CHECK(result.nodeId == 10);
    CHECK(result.nodeId != selectedNow);
    CHECK(result.pin == 1);
    CHECK(result.path == "textures/photo.png");
}

void StaleAndCancelledRequestsDoNotApply() {
    EditorSession session;
    const uint64_t epoch = 4;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    std::string openError;
    CHECK(session.OpenSaveAs(epoch, openError));
    const EditorSession::Result stale = session.CompleteSaveAs(epoch + 1, true, "shaders/chosen.frag");
    CHECK(stale.action == EditorSession::Result::Action::Cancelled);
    CHECK(!stale.explanation.empty());

    session.OpenLoadTexture(10, 0, epoch);
    const EditorSession::Result dead = session.CompleteTexture(epoch, false, "textures/photo.png");
    CHECK(dead.action == EditorSession::Result::Action::Cancelled);

    session.OpenLoadTexture(10, 0, epoch);
    session.CancelActive("Texture load was cancelled.");
    const EditorSession::Result cancelled = session.CompleteTexture(epoch, true, "textures/photo.png");
    CHECK(cancelled.action == EditorSession::Result::Action::Cancelled);
    CHECK(!session.RequestOpen());

    session.OpenSaveAs(epoch, openError);
    session.NoteNodeRemoved(10);
    CHECK(!session.RequestOpen());
    CHECK(session.BoundNodeId() < 0);
    const EditorSession::Result removed = session.CompleteSaveAs(epoch, false, "shaders/chosen.frag");
    CHECK(removed.action == EditorSession::Result::Action::Cancelled);

    session.BindShader(10, "shaders/a.frag", "shader-a");
    session.OpenLoadTexture(10, 0, epoch);
    session.ClearForEmptyScene();
    CHECK(!session.RequestOpen());
    CHECK(session.Text().empty());
    CHECK(session.BoundNodeId() < 0);
}

void DirtyHotReloadAsks() {
    EditorSession session;
    session.BindShader(10, "shaders/a.frag", "shader-a");
    CHECK(session.DecideHotReload(10, false) == EditorSession::HotReload::Ignore);
    CHECK(session.DecideHotReload(10, true) == EditorSession::HotReload::Apply);

    session.NoteEditorText("shader-a-edited");
    CHECK(session.Dirty());
    CHECK(session.Text() == "shader-a-edited");
    CHECK(session.DecideHotReload(10, true) == EditorSession::HotReload::Ask);
    CHECK(session.Text() == "shader-a-edited");
    CHECK(session.DecideHotReload(11, true) == EditorSession::HotReload::Apply);
    CHECK(session.DecideHotReload(10, false) == EditorSession::HotReload::Ignore);

    std::string openError;
    CHECK(session.OpenSaveAs(2, openError));
    const uint64_t revision = session.Revision();
    session.ReplaceFromDisk("from-disk");
    CHECK(session.Revision() != revision);
    CHECK(session.Text() == "from-disk");
    CHECK(!session.Dirty());
    const EditorSession::Result result = session.CompleteSaveAs(2, true, "shaders/chosen.frag");
    CHECK(result.action == EditorSession::Result::Action::Cancelled);
    CHECK(session.Text() == "from-disk");
}

} // namespace

void TestEditor() {
    ImportDoesNotRetargetTheDocument();
    UncertainBindingRefusesDirectSave();
    SaveAsKeepsTheNodeItWasOpenedFor();
    SaveAsWithoutRebindTargetsTheCapturedNode();
    TextureRequestCannotMoveOntoAnotherNode();
    TextureRequestIgnoresALaterSelection();
    StaleAndCancelledRequestsDoNotApply();
    DirtyHotReloadAsks();
}
