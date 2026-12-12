#pragma once

#include <GL/glew.h>
#include <CubismFramework.hpp>
#include <Model/CubismUserModel.hpp>
#include <Motion/CubismMotion.hpp>
#include <ICubismAllocator.hpp>
#include <Math/CubismMatrix44.hpp>
#include <SFML/Graphics.hpp>
#include <string>
#include <vector>

class L2DAllocator : public Csm::ICubismAllocator {
public:
    void* Allocate(const Csm::csmSizeType size) override { return std::malloc(size); }
    void Deallocate(void* memory) override { std::free(memory); }
    void* AllocateAligned(const Csm::csmSizeType size, const Csm::csmUint32 alignment) override;
    void DeallocateAligned(void* alignedMemory) override;
};

class L2DModel : public Csm::CubismUserModel {
public:
    L2DModel() = default;
    ~L2DModel() override;

    bool LoadAssets(const std::string& dir, const std::string& fileName);
    void Update(float deltaTime);
    void Draw(int windowWidth, int windowHeight, float posX, float posY, float scale);

private:
    std::vector<GLuint> _textures;
		Csm::CubismPose* _pose = nullptr;
    Csm::ICubismModelSetting* _modelSetting = nullptr;
    Csm::CubismMotion* _idleMotion = nullptr;
};
