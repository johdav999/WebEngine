#pragma once
#include <dna/BinaryStreamWriter.h>
#include <pma/ScopedPtr.h>
#include <trio/streams/MemoryStream.h>
#include <status/Status.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

// Deliberately synthetic ellipsoid fixture. Not a MetaHuman likeness/quality asset.
inline std::vector<std::byte> makeMetaHumanDnaFixture(bool invalidCoordinates=false) {
    auto stream=pma::makeScoped<trio::MemoryStream>();
    auto w=pma::makeScoped<dna::BinaryStreamWriter>(stream.get());
    w->setName("Synthetic DNA integration fixture");w->setLODCount(1);
    w->setTranslationUnit(dna::TranslationUnit::cm);w->setRotationUnit(dna::RotationUnit::degrees);
    w->setCoordinateSystem({dna::Direction::right,dna::Direction::up,invalidCoordinates?dna::Direction::right:dna::Direction::back});
    w->setRotationSequence(dna::RotationSequence::xyz);w->setFaceWindingOrder(dna::FaceWindingOrder::ccw);
    const char* controls[]={"jawOpen","mouthSmileLeft","mouthSmileRight","eyeBlinkLeft","eyeBlinkRight",
        "eyeLookUpLeft","eyeLookDownLeft","eyeLookInLeft","eyeLookOutLeft",
        "eyeLookUpRight","eyeLookDownRight","eyeLookInRight","eyeLookOutRight"};
    for(std::uint16_t i=0;i<13;++i)w->setRawControlName(i,controls[i]);
    const char* joints[]={"root","jaw","eyeLeft","eyeRight"};
    const std::uint16_t hierarchy[]={0,0,0,0},jointIndices[]={0,1,2,3};
    const dna::Vector3 translations[]={{0,0,0},{0,151,0},{3.5f,163,7.5f},{-3.5f,163,7.5f}};
    const dna::Vector3 rotations[4]{};
    for(std::uint16_t i=0;i<4;++i){w->setJointName(i,joints[i]);w->setJointTranslationRepresentation(i,dna::TranslationRepresentation::Vector);w->setJointRotationRepresentation(i,dna::RotationRepresentation::EulerAngles);w->setJointScaleRepresentation(i,dna::ScaleRepresentation::Vector);}
    w->setJointHierarchy(hierarchy,4);w->setJointIndices(0,jointIndices,4);w->setLODJointMapping(0,0);
    w->setNeutralJointTranslations(translations,4);w->setNeutralJointRotations(rotations,4);
    w->setJointRowCount(36);w->setJointColumnCount(13);
    const std::uint16_t outputs[]={12,25,34,21,22,30,31};
    const std::uint16_t inputs[]={0,3,4,5,6,7,8,9,10,11,12};
    std::array<float,7*11> values{};
    values[0]=20;values[1*11+1]=-.9f;values[2*11+2]=-.9f;
    values[3*11+3]=-25;values[3*11+4]=25;values[4*11+5]=-30;values[4*11+6]=30;
    values[5*11+7]=-25;values[5*11+8]=25;values[6*11+9]=30;values[6*11+10]=-30;
    const std::uint16_t rows[]={7};
    w->setJointGroupLODs(0,rows,1);w->setJointGroupInputIndices(0,inputs,11);w->setJointGroupOutputIndices(0,outputs,7);
    w->setJointGroupValues(0,values.data(),static_cast<std::uint32_t>(values.size()));w->setJointGroupJointIndices(0,jointIndices,4);
    const std::uint16_t shapeIndices[]={0,1},shapeInputs[]={1,2},shapeLods[]={2};
    w->setBlendShapeChannelName(0,"smileLeft");w->setBlendShapeChannelName(1,"smileRight");
    w->setBlendShapeChannelIndices(0,shapeIndices,2);w->setLODBlendShapeChannelMapping(0,0);
    w->setBlendShapeChannelInputIndices(shapeInputs,2);w->setBlendShapeChannelOutputIndices(shapeIndices,2);w->setBlendShapeChannelLODs(shapeLods,1);
    const std::uint16_t zero[]={0};w->setAnimatedMapLODs(zero,1);w->setAnimatedMapIndices(0,nullptr,0);w->setLODAnimatedMapMapping(0,0);
    const std::uint16_t meshes[]={0,1,2,3,4};w->setMeshIndices(0,meshes,5);w->setLODMeshMapping(0,0);
    w->setMeshBlendShapeChannelMapping(0,0,0);w->setMeshBlendShapeChannelMapping(1,0,1);
    const char* names[]={"head","eyeLeft","eyeRight","pupilLeft","pupilRight"};
    const std::array<float,3> centers[]={{0,160,0},{3.5f,163,7.5f},{-3.5f,163,7.5f},{3.5f,163,9.55f},{-3.5f,163,9.55f}};
    const std::array<float,3> radii[]={{10,14,9},{2.2f,2.2f,2.2f},{2.2f,2.2f,2.2f},{.85f,.85f,.3f},{.85f,.85f,.3f}};
    constexpr std::uint32_t rings=16,segments=24;
    for(std::uint16_t m=0;m<5;++m){w->setMeshName(m,names[m]);std::vector<dna::Position> positions;std::vector<dna::Normal> normals;std::vector<dna::TextureCoordinate> uv;std::vector<dna::VertexLayout> layouts;
        for(std::uint32_t y=0;y<=rings;++y)for(std::uint32_t x=0;x<=segments;++x){float theta=3.14159265359f*float(y)/rings,phi=6.28318530718f*float(x)/segments;
            float nx=std::sin(theta)*std::cos(phi),ny=std::cos(theta),nz=std::sin(theta)*std::sin(phi);
            auto i=static_cast<std::uint32_t>(positions.size());positions.push_back({centers[m][0]+nx*radii[m][0],centers[m][1]+ny*radii[m][1],centers[m][2]+nz*radii[m][2]});
            normals.push_back({nx,ny,nz});uv.push_back({float(x)/segments,1-float(y)/rings});layouts.push_back({i,i,i});
        }
        w->setVertexPositions(m,positions.data(),static_cast<std::uint32_t>(positions.size()));w->setVertexNormals(m,normals.data(),static_cast<std::uint32_t>(normals.size()));
        w->setVertexTextureCoordinates(m,uv.data(),static_cast<std::uint32_t>(uv.size()));w->setVertexLayouts(m,layouts.data(),static_cast<std::uint32_t>(layouts.size()));
        std::uint32_t face=0;
        for(std::uint32_t y=0;y<rings;++y)for(std::uint32_t x=0;x<segments;++x){auto a=y*(segments+1)+x,b=a+segments+1;std::uint32_t t1[]={a,a+1,b},t2[]={a+1,b+1,b};if(y>0)w->setFaceVertexLayoutIndices(m,face++,t1,3);if(y+1<rings)w->setFaceVertexLayoutIndices(m,face++,t2,3);}
        w->setMaximumInfluencePerVertex(m,2);
        for(std::uint32_t v=0;v<positions.size();++v){std::uint16_t joint=m==0?0:(m==1||m==3?2:3);float one=1;
            if(m==0&&positions[v].y<157){const std::uint16_t ids[]={0,1};float jaw=std::min(1.f,(157-positions[v].y)/6);const float weights[]={1-jaw,jaw};w->setSkinWeightsJointIndices(m,v,ids,2);w->setSkinWeightsValues(m,v,weights,2);}
            else{w->setSkinWeightsJointIndices(m,v,&joint,1);w->setSkinWeightsValues(m,v,&one,1);}
        }
        if(m==0)for(std::uint16_t s=0;s<2;++s){std::vector<std::uint32_t> ids;std::vector<dna::Delta> deltas;
            for(std::uint32_t v=0;v<positions.size();++v){auto p=positions[v];float side=s==0?p.x:-p.x;if(side>0&&p.z>0&&p.y<161&&p.y>151){ids.push_back(v);deltas.push_back({0,.8f*(side/10),.2f});}}
            w->setBlendShapeChannelIndex(m,s,s);w->setBlendShapeTargetVertexIndices(m,s,ids.data(),static_cast<std::uint32_t>(ids.size()));w->setBlendShapeTargetDeltas(m,s,deltas.data(),static_cast<std::uint32_t>(deltas.size()));
        }
    }
    w->write();if(!sc::Status::isOk())throw std::runtime_error("Synthetic DNA write failed");
    std::vector<std::byte> bytes(static_cast<std::size_t>(stream->size()));stream->seek(0);stream->read(reinterpret_cast<char*>(bytes.data()),bytes.size());return bytes;
}
