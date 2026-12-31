#include "engine/DemoOpinions.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/JsonFields.hpp"
#include "engine/Log.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

struct OpinionStyle {
    static constexpr bool omitsEmpty = false;
    static constexpr bool checksWriting = false;
    static constexpr bool sortsNames = false;
};

constexpr int opinionsFormat = 1;

struct KeptOpinions {
    std::vector<DemoOpinion> opinions;
};

bool validRating(const std::optional<int>& rating)
{
    return !rating || (*rating >= DemoOpinion::lowestRating && *rating <= DemoOpinion::highestRating);
}

template <class Archive>
void fields(Archive& json, Field<Archive, KeptOpinions>& kept)
{
    int format = opinionsFormat;
    json("format", format);
    json.check(format == opinionsFormat, "is from another version of the demo");
    json("opinions", kept.opinions);
}

} // namespace

template <class Archive>
void fields(Archive& json, Field<Archive, DemoOpinion>& opinion)
{
    json("level", opinion.level);
    json("good", opinion.good);
    json("difficult", opinion.difficult);
    json("text", opinion.text);
    json.check(validRating(opinion.good) && validRating(opinion.difficult), "has a rating that is not from 1 to 5");
}

DemoOpinions::DemoOpinions(std::filesystem::path file)
    : file_(std::move(file))
{
    std::ifstream input(file_, std::ios::binary);
    if (!input) return;
    const std::string text { std::istreambuf_iterator<char>(input), {} };
    input.close();
    try {
        KeptOpinions kept;
        readJson<OpinionStyle>(nlohmann::json::parse(text), kept, { nullptr, "opinions" });
        opinions_ = std::move(kept.opinions);
    } catch (const std::exception& error) {
        auto aside = file_;
        aside += ".unreadable";
        std::error_code failure;
        std::filesystem::rename(file_, aside, failure);
        log::error(log::Category::Persistence)
            << "Could not read the opinions, so they were set aside: " << error.what();
    }
}

const DemoOpinion* DemoOpinions::find(int level) const
{
    const auto found = std::ranges::find(opinions_, level, &DemoOpinion::level);
    return found == opinions_.end() ? nullptr : &*found;
}

std::size_t DemoOpinions::countIn(const DemoList& list) const
{
    return static_cast<std::size_t>(std::ranges::count_if(opinions_,
        [&](const DemoOpinion& opinion) { return list.find(opinion.level).has_value(); }));
}

void DemoOpinions::keep(const DemoOpinion& opinion)
{
    const auto found = std::ranges::find(opinions_, opinion.level, &DemoOpinion::level);
    if (found != opinions_.end() ? *found == opinion : opinion.empty()) return;
    if (opinion.empty()) opinions_.erase(found);
    else if (found != opinions_.end()) *found = opinion;
    else opinions_.push_back(opinion);

    std::string text;
    writeJson<OpinionStyle>(text, KeptOpinions { opinions_ }, { nullptr, "opinions" });
    if (file_.has_parent_path()) std::filesystem::create_directories(file_.parent_path());
    atomicFile::write(file_, text);
}

std::string sharedOpinionsText(const DemoList& list, const DemoOpinions& opinions,
    std::span<const DemoResult> solved, std::string_view when)
{
    using Json = nlohmann::ordered_json;
    const auto rating = [](const std::optional<int>& value) { return value ? Json(*value) : Json(nullptr); };
    Json levels = Json::array();
    for (const DemoGroup& group : list.groups) {
        for (const DemoLevel& level : group.levels) {
            const DemoOpinion* opinion = opinions.find(level.number);
            if (opinion == nullptr) continue;
            const auto result = std::ranges::find(solved, level.number, &DemoResult::level);
            const bool done = result != solved.end();
            levels.push_back(Json {
                { "group", group.name },
                { "level", level.name },
                { "originalName", level.originalName },
                { "number", level.number },
                { "puzzle", level.puzzle },
                { "howGood", rating(opinion->good) },
                { "howDifficult", rating(opinion->difficult) },
                { "opinion", opinion->text },
                { "solved", done },
                { "bestMoves", done ? rating(result->bestMoves) : Json(nullptr) },
                { "bestSeconds", done && result->bestSeconds
                        ? Json(std::round(*result->bestSeconds)) : Json(nullptr) },
            });
        }
    }
    const Json shared {
        { "format", opinionsFormat },
        { "demo", list.title },
        { "build", list.build },
        { "shared", when },
        { "levelsInDemo", list.levelCount() },
        { "levelsSolved", solved.size() },
        { "opinions", std::move(levels) },
    };
    return shared.dump(2, ' ', false, Json::error_handler_t::replace) + '\n';
}

} // namespace sokoban
