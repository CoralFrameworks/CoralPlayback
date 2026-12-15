/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef CORAL_TESTS_TESTASSETS_H
#define CORAL_TESTS_TESTASSETS_H

#include <filesystem>
#include <string>

namespace coral::test {

/**
 * The media-fixture root supplied at configure time as CORAL_TEST_DATA_DIR.
 *
 * <p>The repository does not ship the fixtures anymore: assets/ was removed to avoid redistributing
 * copyrighted media. A test that needs one of those files skips unless the caller points
 * CORAL_TEST_DATA_DIR at a local directory with the layout documented in README.md.
 */
inline std::filesystem::path testAssetRoot() {
#if defined(CORAL_ASSETS_DIR)
  return std::filesystem::path(CORAL_ASSETS_DIR);
#else
  return {};
#endif
}

/** The message every media-fixture test uses when it decides to skip. */
inline std::string testAssetMissing(const std::filesystem::path& path) {
  if (testAssetRoot().empty()) {
    return "test fixture " + path.filename().string() +
           " is unavailable because CORAL_TEST_DATA_DIR is not configured; pass "
           "-DCORAL_TEST_DATA_DIR=<local-assets-dir> (the repository no longer ships assets/)";
  }
  return "test fixture is missing: " + path.string() +
         "; set CORAL_TEST_DATA_DIR to a local directory containing the fixtures listed in "
         "README.md under Tests";
}

} // namespace coral::test

#endif // CORAL_TESTS_TESTASSETS_H
