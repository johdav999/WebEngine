#include "engine/cooked_manifest.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>

namespace engine {
namespace {
void require(bool condition,const char* reason) {
    if(!condition) throw std::invalid_argument(reason);
}

std::string_view take(std::string_view& remaining,char delimiter) {
    const auto end=remaining.find(delimiter);
    const auto value=remaining.substr(0,end);
    remaining=end==remaining.npos ? std::string_view{} : remaining.substr(end+1);
    return value;
}

AssetId parseId(std::string_view value) {
    require(!value.empty() && value.size()<=1024 && value.back()!='/',"Invalid cooked asset ID");
    auto remaining=value;
    while(!remaining.empty()) {
        const auto segment=take(remaining,'/');
        require(!segment.empty() && segment!="." && segment!="..","Invalid cooked ID path segment");
        for(char c:segment) {
            const bool alphanumeric=(c>='0' && c<='9') || (c>='A' && c<='Z') || (c>='a' && c<='z');
            require(alphanumeric || c=='_' || c=='-' || c=='.',"Invalid cooked ID character");
        }
    }
    return AssetId(std::string(value));
}

CookedKind parseKind(std::string_view value) {
    if(value=="mesh") return CookedKind::Mesh;
    if(value=="texture") return CookedKind::Texture;
    if(value=="terrain") return CookedKind::Terrain;
    throw std::invalid_argument("Unknown cooked object type");
}
}

std::string CookedAssetEntry::objectPath() const {
    require(sha256.size()==64 && std::all_of(sha256.begin(),sha256.end(),[](char c) {
        return (c>='0' && c<='9') || (c>='a' && c<='f');
    }),"Invalid cooked object digest");
    require(bytes>0 && bytes<=CookedManifest::maxObjectBytes,"Invalid cooked object size");
    require(kind==CookedKind::Mesh || kind==CookedKind::Texture || kind==CookedKind::Terrain,
        "Invalid cooked object type");
    return "objects/"+sha256+".wecook";
}

std::shared_ptr<const CookedManifest> CookedManifest::parse(std::span<const std::byte> bytes) {
    require(!bytes.empty() && bytes.size()<=maxBytes,"Invalid cooked manifest size");
    std::string_view remaining(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    require(take(remaining,'\n')=="WECOOK\t1","Unsupported cooked manifest version");
    auto manifest=std::shared_ptr<CookedManifest>(new CookedManifest);
    while(!remaining.empty()) {
        auto line=take(remaining,'\n');
        require(manifest->entries_.size()<4096 && !line.empty() && line.back()!='\t',
            "Invalid cooked manifest row or entry limit");
        const auto id=parseId(take(line,'\t'));
        const auto kind=parseKind(take(line,'\t'));
        const auto digest=take(line,'\t');
        const auto length=take(line,'\t');
        std::size_t size=0;
        require(!length.empty(),"Missing cooked object size");
        const auto [end,error]=std::from_chars(length.data(),length.data()+length.size(),size);
        require(error==std::errc{} && end==length.data()+length.size(),"Invalid cooked object size");
        CookedAssetEntry entry{id,kind,std::string(digest),size,{}};
        (void)entry.objectPath();
        while(!line.empty()) {
            auto dep=parseId(take(line,'\t'));
            require(entry.dependencies.size()<64 && std::find(entry.dependencies.begin(),
                entry.dependencies.end(),dep)==entry.dependencies.end(),"Duplicate or excessive cooked dependencies");
            entry.dependencies.push_back(std::move(dep));
        }
        require(manifest->entries_.emplace(id.value(),std::move(entry)).second,"Duplicate cooked asset ID");
    }
    require(!manifest->entries_.empty(),"Empty cooked manifest");
    // Memoize the longest remaining path so row order cannot bypass the depth limit.
    std::map<std::string,std::size_t> depths;
    const auto visit=[&](auto&& self,const CookedAssetEntry& entry,std::size_t depth)->std::size_t {
        require(depth<=64,"Cooked dependency depth exceeds limit");
        const auto [it,inserted]=depths.emplace(entry.id.value(),0);
        if(!inserted) {
            require(it->second!=0,"Cyclic cooked dependency");
            return it->second;
        }
        std::size_t longest=1;
        for(const auto& dep:entry.dependencies) {
            const auto found=manifest->entries_.find(dep.value());
            require(found!=manifest->entries_.end(),"Missing cooked dependency");
            longest=std::max(longest,1+self(self,found->second,depth+1));
        }
        require(longest<=64,"Cooked dependency depth exceeds limit");
        return it->second=longest;
    };
    for(const auto& [id,entry]:manifest->entries_) visit(visit,entry,1);
    return manifest;
}

std::vector<AssetId> CookedManifest::closure(std::span<const AssetId> roots) const {
    std::vector<AssetId> result;
    std::set<std::string> seen;
    const auto collect=[&](auto&& self,const AssetId& id)->void {
        if(!seen.insert(id.value()).second) return;
        const auto found=entries_.find(id.value());
        require(found!=entries_.end(),"Unknown cooked asset in preparation");
        for(const auto& dep:found->second.dependencies) self(self,dep);
        result.push_back(id);
    };
    for(const auto& root:roots) collect(collect,root);
    return result;
}
}
