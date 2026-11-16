#include "engine/metahuman_dialogue.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace engine;
namespace {
void check(bool value) {
    if (!value) throw std::runtime_error("Timeline contract check failed");
}
void close(float actual, float expected) { check(std::abs(actual - expected) < 1e-6f); }
float weight(const MetaHumanEmotionTimeline& timeline, double time, MetaHumanEmotion emotion) {
    return timeline.sample(time)[static_cast<std::size_t>(emotion)];
}
template<class Action> void rejects(Action action) {
    bool rejected = false;
    try { action(); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected);
}
}

int main() {
    using E = MetaHumanEmotion;
    MetaHumanEmotionTimeline timeline({{1, E::Anger, .8f}, {3, E::Surprise, .4f}, {4, E::Surprise, .8f}});
    close(weight(timeline, 0, E::Anger), 0);
    close(weight(timeline, .25, E::Anger), .125f); // Smoothstep, not linear.
    close(weight(timeline, 1, E::Anger), .8f);
    close(weight(timeline, 2, E::Anger), .4f);
    close(weight(timeline, 2, E::Surprise), .2f);
    close(weight(timeline, 3.5, E::Surprise), .6f);
    close(weight(timeline, 5, E::Surprise), .8f);
    close(weight(MetaHumanEmotionTimeline({{0, E::Anger, 1}}), 0, E::Anger), 1);
    rejects([&]{timeline.tag({6, E::Fear, .2f}, 5);});
    rejects([&]{timeline.tag({2, E::Fear, 2}, 5);});
    rejects([&]{MetaHumanEmotionTimeline duplicate({{1, E::Fear, 1}, {1, E::Neutral, 0}});});
    check(timeline.keys().size() == 3);
    timeline.tag({3, E::Fear, .3f}, 5);
    close(weight(timeline, 3, E::Fear), .3f);
    timeline.tag({2, E::Neutral, 0}, 5);
    close(weight(timeline, 2, E::Anger), 0);
    check(timeline.remove(2) && !timeline.remove(2));
    MetaHumanDialogueLine line{"welcome", "en-us", 1, "Welcome", std::string(64, 'a'),
                               std::string(64, 'b'), timeline};
    const auto json = encodeMetaHumanEmotionTimeline(line);
    const auto decoded = parseMetaHumanEmotionTimeline(json, line, 5);
    check(decoded.keys().size() == timeline.keys().size());
    close(weight(decoded, 3, E::Fear), .3f);
    rejects([&]{parseMetaHumanEmotionTimeline(json, line, 3.99);});
    line.audioSha256.assign(64, 'e');
    rejects([&]{parseMetaHumanEmotionTimeline(json, line, 5);});
    std::cout << "MetaHuman emotion timeline contracts passed\n";
}
