#include <gtest/gtest.h>

#include "rune/version.hpp"

TEST(VersionTest, ReportsDevelopmentVersion) {
  EXPECT_EQ(rune::kVersion, "0.1.0-dev");
}
