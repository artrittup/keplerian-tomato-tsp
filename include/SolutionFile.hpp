#pragma once

#include "Solution.hpp"

#include <cstddef>
#include <filesystem>

// Classic-locale optimizer export, with lengths determined by the dataset.
Solution readSolutionFile(const std::filesystem::path &path, std::size_t tomatoCount);
