#pragma once

#include "Effect.h"
#include "TextureSpec.h"

#include <string>

class ImageEffect : public Effect {
public:
    ImageEffect();
    ~ImageEffect() override;

    void Load() override;
    void Render() override;
    void RenderUI() override;
    void Update(float time) override;
    void ResetParameters() override;

    GLuint GetOutputTexture() const override;
    bool GetOutputSize(int& width, int& height) const override;
    const std::string& LoadNotice() const override { return m_loadNotice; }
    bool LoadImage(const std::string& path);

    nlohmann::json Serialize() const override;
    void Deserialize(const nlohmann::json& j) override;

    std::unique_ptr<Effect> Clone() const override;

private:
    void ApplySamplerState();
    void RememberPath(const std::string& path);

    GLuint m_textureID = 0;
    int m_width = 0;
    int m_height = 0;
    TextureWrap m_wrap = TextureWrap::Repeat;
    TextureFilter m_filter = TextureFilter::Mipmap;
    std::string m_imagePath;
    std::string m_loadNotice;
    char m_imagePathBuffer[256] = "";
};
