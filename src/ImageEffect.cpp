#include "ImageEffect.h"

#include "TextureCache.h"
#include "TimelineModel.h"
#include "imgui.h"
#include "ImGuiFileDialog.h"

#include <glad/glad.h>

#include <cstring>

namespace {

void CopyPathBuffer(char* dest, size_t size, const std::string& path) {
    if (size == 0)
        return;
    const size_t count = path.size() < size - 1 ? path.size() : size - 1;
    if (count > 0)
        std::memcpy(dest, path.data(), count);
    dest[count] = '\0';
}

} // namespace

ImageEffect::ImageEffect()
    : Effect() {
    name = "Image Loader";
    m_width = 0;
    m_height = 0;
    m_textureID = 0;
}

ImageEffect::~ImageEffect() {
    if (m_textureID != 0)
        glDeleteTextures(1, &m_textureID);
}

void ImageEffect::Render() {
    // The loader has no framebuffer. Its picture is the texture it holds.
}

void ImageEffect::Update(float time) {
    (void)time;
}

void ImageEffect::Load() {
}

void ImageEffect::ResetParameters() {
}

GLuint ImageEffect::GetOutputTexture() const {
    return m_textureID;
}

bool ImageEffect::GetOutputSize(int& width, int& height) const {
    if (m_textureID == 0 || m_width <= 0 || m_height <= 0)
        return false;
    width = m_width;
    height = m_height;
    return true;
}

void ImageEffect::RememberPath(const std::string& path) {
    m_imagePath = path;
    CopyPathBuffer(m_imagePathBuffer, sizeof(m_imagePathBuffer), path);
}

void ImageEffect::ApplySamplerState() {
    if (m_textureID == 0)
        return;
    glBindTexture(GL_TEXTURE_2D, m_textureID);
    const GLint wrap = static_cast<GLint>(TextureWrapGl(m_wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(TextureMinFilterGl(m_filter)));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(TextureMagFilterGl(m_filter)));
    if (m_filter == TextureFilter::Mipmap)
        glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool ImageEffect::LoadImage(const std::string& path) {
    // Upload the new image fully before touching the old texture. A failed
    // read leaves the picture and the path that were already loaded.
    const TextureLoadResult uploaded = UploadLinearTexture(path, m_wrap, m_filter);
    if (!uploaded.ok || uploaded.id == 0) {
        m_loadNotice = "Could not load image '" + path + "'.";
        ReportTextureWarningOnce("image:" + path, "Image loader '" + name + "': could not load '" + path + "'.");
        return false;
    }

    if (m_textureID != 0) {
        GLuint previous = m_textureID;
        glDeleteTextures(1, &previous);
    }
    m_textureID = static_cast<GLuint>(uploaded.id);
    m_width = uploaded.width;
    m_height = uploaded.height;
    RememberPath(path);
    m_loadNotice.clear();
    return true;
}

void ImageEffect::RenderUI() {
    ImGui::InputText("##ImagePath", m_imagePathBuffer, sizeof(m_imagePathBuffer), ImGuiInputTextFlags_ReadOnly);
    ImGui::SameLine();
    if (ImGui::Button("Load Image")) {
        ImGuiFileDialog::Instance()->OpenDialog("LoadImageDlgKey", "Choose Image File", ".jpg,.jpeg,.png,.bmp", IGFD::FileDialogConfig{".", "", "", 1, nullptr, ImGuiFileDialogFlags_None, {}, 250.0f, {}});
    }

    if (ImGuiFileDialog::Instance()->Display("LoadImageDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            LoadImage(filePathName);
        }
        ImGuiFileDialog::Instance()->Close();
    }

    int wrapIndex = static_cast<int>(m_wrap);
    if (ImGui::Combo("Wrap", &wrapIndex, "Repeat\0Clamp\0Mirror\0")) {
        m_wrap = static_cast<TextureWrap>(wrapIndex);
        ApplySamplerState();
    }
    int filterIndex = static_cast<int>(m_filter);
    if (ImGui::Combo("Filter", &filterIndex, "Nearest\0Linear\0Mipmap\0")) {
        m_filter = static_cast<TextureFilter>(filterIndex);
        ApplySamplerState();
    }

    if (!m_loadNotice.empty())
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "%s", m_loadNotice.c_str());

    if (m_textureID != 0) {
        ImGui::Text("Size: %d x %d", m_width, m_height);
        ImGui::Image((void*)(intptr_t)m_textureID, ImVec2(128, 128), ImVec2(0, 1), ImVec2(1, 0));
    }
}

nlohmann::json ImageEffect::Serialize() const {
    nlohmann::json j;
    j["id"] = this->id;
    j["name"] = this->name;
    j["startTime"] = this->startTime;
    j["endTime"] = this->endTime;
    WriteStoredTrack(j, track);
    j["type"] = "ImageEffect";
    j["imagePath"] = m_imagePath;
    j["wrap"] = TextureWrapName(m_wrap);
    j["filter"] = TextureFilterName(m_filter);
    WriteTransitionIn(j, transitionIn);
    return j;
}

void ImageEffect::Deserialize(const nlohmann::json& j) {
    if (j.contains("name") && j["name"].is_string())
        name = j["name"].get<std::string>();
    if (j.contains("startTime") && j["startTime"].is_number())
        startTime = j["startTime"].get<float>();
    if (j.contains("endTime") && j["endTime"].is_number())
        endTime = j["endTime"].get<float>();
    track = ReadStoredTrack(j);
    ReadTransitionIn(j, transitionIn);

    // Missing keys are today's sampler: repeat + trilinear.
    if (j.contains("wrap") && j["wrap"].is_string())
        m_wrap = TextureWrapFromName(j["wrap"].get<std::string>());
    if (j.contains("filter") && j["filter"].is_string())
        m_filter = TextureFilterFromName(j["filter"].get<std::string>());

    if (j.contains("imagePath") && j["imagePath"].is_string()) {
        const std::string path = j["imagePath"].get<std::string>();
        if (!path.empty()) {
            if (!LoadImage(path))
                RememberPath(path);
        }
    }
}

std::unique_ptr<Effect> ImageEffect::Clone() const {
    auto newEffect = std::make_unique<ImageEffect>();
    newEffect->name = this->name + " (Copy)";
    newEffect->transitionIn = this->transitionIn;
    newEffect->m_wrap = this->m_wrap;
    newEffect->m_filter = this->m_filter;
    if (!this->m_imagePath.empty())
        newEffect->LoadImage(this->m_imagePath);
    return newEffect;
}
