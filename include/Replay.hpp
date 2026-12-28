#pragma once
#include "MatchingEngine.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

// All inputs are generated outside the timed region.
std::vector<Event> generateEvents(std::size_t count, std::uint32_t seed, std::size_t depth,
                                  int ticksPerSide = 32);
void verifyReplay(const std::vector<Event>& events, bool exhaustive);
