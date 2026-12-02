#pragma once
#include "engine/node.hpp"

namespace engine::detail {
// Authoring operations address saved identities even under a disabled parent.
template<class Visitor>
void visitPrefabNodes(const Node& node,const Visitor& visit) {
    if(node.isPendingRemoval() || node.archiveTransient()) return;
    visit(node);
    for(const auto& child:node.children()) visitPrefabNodes(*child,visit);
}
}
