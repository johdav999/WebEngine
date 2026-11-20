#pragma once
#include "engine/camera_component.hpp"
#include "engine/scene.hpp"
#include "engine/skeletal_mesh_component.hpp"

namespace engine::temporal_motion_example {
// Two otherwise identical opaque draws whose movement comes from different
// sources. The rig changes its joint palette without moving its model matrix.
class Fixture {
    Actor& root_;
    std::shared_ptr<const Mesh> rigidMesh_,skinMesh_;
    MeshComponent* rigid_=nullptr;
    SkeletalMeshComponent* skin_=nullptr;
public:
    Fixture(Actor& root,CameraComponent& camera):root_(root) {
        camera.transform={};camera.transform.position={0,0,5};camera.lookAt({});
        camera.setOrthographic(3,.1f,30);camera.setViewport({0,0,1,1});camera.setVisibilityMask(1);
        auto texture=std::make_shared<Texture>();
        texture->width=texture->height=32;texture->pixels.resize(32*32*4);
        for(unsigned y=0;y<32;++y)for(unsigned x=0;x<32;++x) {
            const std::uint8_t value=(x+y)%2==0?250:40;
            const auto offset=(y*32+x)*4;
            texture->pixels[offset]=texture->pixels[offset+1]=texture->pixels[offset+2]=value;
            texture->pixels[offset+3]=255;
        }
        auto material=std::make_shared<Material>();
        material->shader=MaterialShader::Unlit;material->baseColorTexture=texture;
        auto rigid=std::make_shared<Mesh>(*Mesh::plane(1));
        rigid->materials={material};
        rigid->parts={{0,std::uint32_t(rigid->indices.size()),0}};
        rigidMesh_=rigid;
        auto skin=std::make_shared<Mesh>(*rigid);
        auto skeleton=std::make_shared<Skeleton>();
        skeleton->joints.push_back({"Slide",-1,{}});skeleton->bindings={{},{0,Mat4::identity()}};
        skin->skeleton=skeleton;
        skin->skin.resize(skin->vertices.size());
        for(auto& vertex:skin->skin)vertex.joints[0]=1;
        skinMesh_=skin;
        setPosition(false);
    }
    void setPosition(bool moved,bool replace=false) {
        if(replace&&rigid_) {
            rigid_->destroy();skin_->destroy();
            rigid_=nullptr;skin_=nullptr;
        }
        if(!rigid_) {
            rigid_=&root_.addChild<MeshComponent>("Rigid translation",rigidMesh_);
            rigid_->transform.position.y=.72f;rigid_->transform.rotation.x=pi/2;
            rigid_->transform.rotation.y=.08f;rigid_->castsShadow=false;rigid_->color={1,.2f,.1f};
            skin_=&root_.addChild<SkeletalMeshComponent>("Joint translation",skinMesh_);
            skin_->transform.position.y=-.72f;skin_->transform.rotation.x=pi/2;
            skin_->transform.rotation.y=.08f;skin_->castsShadow=false;skin_->color={.1f,1,.2f};
        }
        const float x=moved?.14f:-.04f;
        rigid_->transform.position.x=x;
        JointPose joint;joint.translation.x=x;
        skin_->skeleton().setPose({&joint,1});
    }
};
}
