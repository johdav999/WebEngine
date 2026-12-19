#include "render_preparation_work.hpp"

namespace engine {
RenderPreparationProgress RenderPreparation::progress() const {
    return work_ ? work_->progress() : RenderPreparationProgress{};
}

void RenderPreparation::cancel() {
    if (work_) work_->cancel();
}
}
