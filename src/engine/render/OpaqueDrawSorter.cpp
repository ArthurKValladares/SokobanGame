#include "engine/render/OpaqueDrawSorter.hpp"

#include <algorithm>

namespace sokoban {

void sortOpaqueDraws(
    std::vector<OpaqueDrawSortItem>& items,
    std::vector<OpaqueDrawBatch>& batches)
{
    std::sort(
        items.begin(), items.end(),
        [](const OpaqueDrawSortItem& left, const OpaqueDrawSortItem& right) {
            const auto order = left.key <=> right.key;
            return order != 0 ? order < 0 : left.drawIndex < right.drawIndex;
        });

    batches.clear();
    batches.reserve(items.size());
    for (std::size_t first = 0; first < items.size();) {
        std::size_t end = first + 1;
        if (items[first].instancable) {
            while (end < items.size() && items[end].instancable &&
                   items[end].key == items[first].key) {
                ++end;
            }
        }
        batches.push_back({ .firstItem = first, .itemCount = end - first });
        first = end;
    }
}

} // namespace sokoban
