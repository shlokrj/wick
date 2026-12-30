#include <gtest/gtest.h>

#include "wick/version.hpp"

TEST(VersionTest, ReportsDevelopmentVersion) {
  EXPECT_EQ(wick::kVersion, "0.1.0-dev");
}
