#include "engine/gui_surface_input.hpp"
#include "engine/mesh_component.hpp"
#include <utility>

namespace engine {
namespace {
class Dispatch {
public:
    explicit Dispatch(bool& active):active_(active) {
        if(active_) throw std::logic_error("Reentrant GUI surface input");
        active_=true;
    }
    ~Dispatch() { active_=false; }
private:
    bool& active_;
};

std::optional<std::uint32_t> triangleSlot(const Mesh& mesh,std::uint32_t triangle) {
    if(mesh.parts.empty()) return 0;
    const auto index=std::size_t(triangle)*3;
    for(const auto& part:mesh.parts)
        if(index>=part.firstIndex&&index-part.firstIndex<part.indexCount) return part.materialIndex;
    return {};
}

constexpr Vec2 outside{-1,-1};
}

const GuiSurfaceBinding* GuiSurfaceInput::binding(ComponentId mesh) const {
    const auto found=std::find_if(bindings_.begin(),bindings_.end(),[&](const auto& entry) { return entry.mesh==mesh; });
    return found==bindings_.end() ? nullptr : &*found;
}

std::optional<Material> GuiSurfaceInput::material(const GuiSurfaceBinding& entry) const {
    const auto* mesh=dynamic_cast<const MeshComponent*>(scene_.findComponent(entry.mesh));
    if(!mesh||!mesh->isActiveInHierarchy()||!mesh->mesh||mesh->opacity<=0
        ||mesh->layer!=RenderLayer::World||mesh->blend!=BlendMode::Opaque) return {};
    if(mesh->mesh->parts.empty()) {
        if(entry.materialSlot!=0) return {};
    } else if(std::none_of(mesh->mesh->parts.begin(),mesh->mesh->parts.end(),
        [&](const auto& part) { return part.materialIndex==entry.materialSlot; })) return {};
    auto material=mesh->resolvedMaterial(entry.materialSlot,false);
    if(material.shader!=MaterialShader::Unlit||material.alphaMode!=AlphaMode::Opaque
        ||material.opacity<=0||material.baseColorSurface!=entry.surface) return {};
    return material;
}

void GuiSurfaceInput::setBindings(std::span<const GuiSurfaceBinding> entries) {
    Dispatch dispatch(dispatching_);
    if(entries.size()>maxBindings) throw std::invalid_argument("Too many GUI surface bindings");
    std::vector<GuiSurfaceBinding> next;
    next.reserve(entries.size());
    for(const auto& entry:entries) {
        if(!entry.surface||!entry.gui||!material(entry)
            ||std::any_of(next.begin(),next.end(),[&](const auto& other) {
                return other.mesh==entry.mesh||other.gui==entry.gui||other.surface==entry.surface;
            })) throw std::invalid_argument("Invalid or duplicate GUI surface binding");
        next.push_back(entry);
    }
    clearHover();
    clearCapture();
    bindings_=std::move(next);
}

void GuiSurfaceInput::clearHover() {
    if(const auto* entry=binding(std::exchange(hover_,{}))) entry->gui->leavePointer();
}

bool GuiSurfaceInput::clearCapture() {
    if(const auto* entry=binding(std::exchange(capture_,{}))) {
        entry->gui->pointer(GuiPointer::Cancel,outside);
        return true;
    }
    return false;
}

bool GuiSurfaceInput::cancel() {
    Dispatch dispatch(dispatching_);
    clearHover();
    return clearCapture();
}

void GuiSurfaceInput::revalidate() {
    if(const auto* entry=binding(hover_);entry&&!material(*entry)) clearHover();
    if(const auto* entry=binding(capture_);entry&&(!material(*entry)||!entry->gui->capturesPointer())) clearCapture();
}

void GuiSurfaceInput::synchronize() {
    Dispatch dispatch(dispatching_);
    revalidate();
}

bool GuiSurfaceInput::capturesPointer() const {
    const auto* entry=binding(capture_);
    return entry&&entry->gui->capturesPointer();
}

std::optional<GuiSurfaceInput::Hit> GuiSurfaceInput::pick(Vec2 pixel,const CameraComponent& camera,PixelViewport viewport) {
    std::array<ComponentId,maxBindings> handles;
    std::size_t count=0;
    for(const auto& entry:bindings_) if(material(entry)) handles[count++]=entry.mesh;
    SelectionQuery query;
    query.occlusion=true;
    query.occluderMask=occluderMask_;
    const auto hit=scene_.selection().resolveMeshPointer(pixel,camera,viewport,{handles.data(),count},query);
    if(!hit||!hit->triangle) return {};
    const auto* entry=binding(hit->surface);
    const auto* mesh=static_cast<const MeshComponent*>(scene_.findComponent(hit->surface));
    if(triangleSlot(*mesh->mesh,*hit->triangle)!=entry->materialSlot) return {};
    const auto effective=material(*entry);
    const Vec2 uv{hit->uv.x*effective->uvScale.x+effective->uvOffset.x,
        hit->uv.y*effective->uvScale.y+effective->uvOffset.y};
    if(!std::isfinite(uv.x)||!std::isfinite(uv.y)||uv.x<0||uv.y<0||uv.x>1||uv.y>1) return {};
    const float width=static_cast<float>(entry->surface->width()),height=static_cast<float>(entry->surface->height());
    return Hit{entry,{std::min(uv.x*width,std::nextafter(width,0.f)),
        std::min(uv.y*height,std::nextafter(height,0.f))}};
}

bool GuiSurfaceInput::pointer(GuiPointer action,std::int32_t id,Vec2 pixel,const CameraComponent& camera,
    PixelViewport viewport,bool extendSelection) {
    Dispatch dispatch(dispatching_);
    revalidate();
    if(action==GuiPointer::Cancel) {
        if(hover_&&hoverId_==id) clearHover();
        return capture_&&captureId_==id&&clearCapture();
    }
    if(capture_&&captureId_!=id) return false;
    const auto hit=pick(pixel,camera,viewport);
    const auto* entry=capture_ ? binding(capture_) : (hit ? hit->binding : nullptr);
    const bool inside=entry&&hit&&hit->binding==entry;
    if(hover_&&(!inside||hover_!=entry->mesh)) clearHover();
    if(!entry) return false;
    if(action==GuiPointer::Down&&capture_) clearCapture();
    if(action==GuiPointer::Move&&!inside) return true;
    const bool wasCaptured=static_cast<bool>(capture_);
    if(action==GuiPointer::Up) capture_={};
    if(inside) {
        hover_=entry->mesh;
        hoverId_=id;
    }
    const bool consumed=entry->gui->pointer(action,inside ? hit->position : outside,extendSelection);
    if(action==GuiPointer::Down&&entry->gui->capturesPointer()) {
        capture_=entry->mesh;
        captureId_=id;
    }
    revalidate();
    return consumed||wasCaptured;
}

bool GuiSurfaceInput::wheel(Vec2 pixel,Vec2 delta,const CameraComponent& camera,PixelViewport viewport) {
    Dispatch dispatch(dispatching_);
    revalidate();
    const auto hit=pick(pixel,camera,viewport);
    if(!hit||(capture_&&capture_!=hit->binding->mesh)) return false;
    return hit->binding->gui->wheel(hit->position,delta);
}

} // namespace engine
