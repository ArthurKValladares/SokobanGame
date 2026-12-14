#include "engine/ui/SvgIcons.hpp"

#include <algorithm>

namespace sokoban {
namespace {

#include "UiIcons.inc"

} // namespace

std::span<const SvgIcon> svgIcons()
{
    return icons;
}

const SvgIcon* findSvgIcon(std::string_view name)
{
    const auto table = svgIcons();
    const auto it = std::ranges::lower_bound(table, name, {}, &SvgIcon::name);
    return it != table.end() && it->name == name ? &*it : nullptr;
}

} // namespace sokoban
