#include "L2DModel.hpp"
#include <CubismModelSettingJson.hpp>
#include <Rendering/OpenGL/CubismRenderer_OpenGLES2.hpp>
#include <Motion/CubismMotion.hpp>
#include <fstream>
#include <iostream>

using namespace Csm;

void* L2DAllocator::AllocateAligned(const csmSizeType size, const csmUint32 alignment) {
    size_t offset = alignment - 1 + sizeof(void*);
    void* allocation = Allocate(size + static_cast<csmUint32>(offset));
    size_t alignedAddress = reinterpret_cast<size_t>(allocation) + sizeof(void*);
    size_t shift = alignedAddress % alignment;
    if (shift) alignedAddress += (alignment - shift);
    void** pAlignedAddress = reinterpret_cast<void**>(alignedAddress);
    pAlignedAddress[-1] = allocation;
    return pAlignedAddress;
}

void L2DAllocator::DeallocateAligned(void* alignedMemory) {
    void** pAlignedAddress = static_cast<void**>(alignedMemory);
    Deallocate(pAlignedAddress[-1]);
}

static std::vector<csmByte> LoadFileBytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<csmByte> buffer(size);
    file.read(reinterpret_cast<char*>(buffer.data()), size);
    return buffer;
}

L2DModel::~L2DModel() {
    for (GLuint tex : _textures) {
        glDeleteTextures(1, &tex);
    }
		if(_pose != nullptr) {
				CubismPose::Delete(_pose);
		}
    delete _modelSetting;
}

bool L2DModel::LoadAssets(const std::string& dir, const std::string& fileName) {
    auto jsonBytes = LoadFileBytes(dir + fileName);
    if (jsonBytes.empty()) return false;

    _modelSetting = new CubismModelSettingJson(jsonBytes.data(), static_cast<csmSizeInt>(jsonBytes.size()));

    // 1. Load .moc3 Model
    std::string mocPath = dir + _modelSetting->GetModelFileName();
    auto mocBytes = LoadFileBytes(mocPath);
	LoadModel(mocBytes.data(), static_cast<csmSizeInt>(mocBytes.size()));
	if(_model == nullptr) {
		std::cerr << "Failed to load .moc3: " << mocPath << "\n";
		return false;
	}
	const csmChar* poseFileName = _modelSetting->GetPoseFileName();
	if (poseFileName != nullptr && poseFileName[0] != '\0') {
		std::string posePath = dir + poseFileName;
		auto poseBytes = LoadFileBytes(posePath);
		if (!poseBytes.empty()) {
			_pose = CubismPose::Create(
				poseBytes.data(),
			  static_cast<csmSizeInt>(poseBytes.size())
			);
	  }
	}

	// 2. Initialize OpenGL Renderer (pass mask/render buffer width & height)
	while (glGetError() != GL_NO_ERROR) {}
	std::cerr << "GL_VERSION: " << reinterpret_cast<const char*>(glGetString(GL_VERSION)) << "\n";
	CreateRenderer(1280, 720, 1);
	auto* l2dRenderer = GetRenderer<Rendering::CubismRenderer_OpenGLES2>();
    if (!l2dRenderer) {
        std::cerr << "Failed to create Live2D OpenGL renderer\n";
        return false;
    }

    // 3. Load Textures via SFML 3 Image -> OpenGL Texture
    for (csmInt32 i = 0; i < _modelSetting->GetTextureCount(); ++i) {
        const csmChar* texName = _modelSetting->GetTextureFileName(i);
        if (!texName || texName[0] == '\0') continue;
        std::string texPath = dir + texName;
        sf::Image img;
        if (!img.loadFromFile(texPath)) continue;

        sf::Vector2u texSize = img.getSize();
        GLuint texId;
        glGenTextures(1, &texId);
        glBindTexture(GL_TEXTURE_2D, texId);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA,
                     static_cast<GLsizei>(texSize.x), static_cast<GLsizei>(texSize.y),
                     0, GL_RGBA, GL_UNSIGNED_BYTE, img.getPixelsPtr());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        l2dRenderer->BindTexture(i, texId);
        _textures.push_back(texId);
    }

    l2dRenderer->IsPremultipliedAlpha(false);

    // 4. Load Idle Motion (if available in model3.json)
    if (_modelSetting->GetMotionCount("Idle") > 0) {
        const csmChar* motionName = _modelSetting->GetMotionFileName("Idle", 0);
        if (motionName && motionName[0] != '\0') {
            auto motionBytes = LoadFileBytes(dir + motionName);
            if (!motionBytes.empty()) {
                _idleMotion = static_cast<CubismMotion*>(
                    LoadMotion(motionBytes.data(), static_cast<csmSizeInt>(motionBytes.size()), "Idle")
                );
                if (_idleMotion) {
                    _idleMotion->SetLoop(true);
                    _motionManager->StartMotionPriority(_idleMotion, false, 1);
                }
            }
        }
    }

    return true;
}

void L2DModel::Update(float deltaTime) {
    _motionManager->UpdateMotion(_model, deltaTime);
		if (_pose != nullptr) {
		    _pose->UpdateParameters(_model, deltaTime);
		}
    _model->Update();
}

void L2DModel::Draw(int windowWidth, int windowHeight, float posX, float posY, float scale) {
    CubismMatrix44 projection;
    float aspect = static_cast<float>(windowHeight) / static_cast<float>(windowWidth);
    projection.Scale(aspect * scale, scale);
    projection.Translate(posX, posY);

    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->SetMvpMatrix(&projection);
    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->DrawModel();
}
