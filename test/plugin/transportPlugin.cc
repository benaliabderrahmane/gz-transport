/*
 * Copyright (C) 2026 Open Source Robotics Foundation
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
*/

#include <gz/msgs/int32.pb.h>

#include <filesystem>
#include <functional>
#include <string>

#include <gz/utils/Environment.hh>

#include "gtest/gtest.h"
#include "gz/transport/Exception.hh"
#include "gz/transport/Node.hh"

using namespace gz;

//////////////////////////////////////////////////
/// \brief Check that a process does not run with another implementation than
/// the one that was asked for: it would not see the other processes.
/// \param[in] _name Name of the implementation.
/// \param[in] _error Part of the expected error.
void ExpectError(const std::string &_name, const std::string &_error)
{
  ASSERT_TRUE(utils::setenv("GZ_TRANSPORT_IMPLEMENTATION", _name));
  try
  {
    transport::Node node;
    FAIL() << "no exception";
  }
  catch (const transport::Exception &_e)
  {
    EXPECT_NE(std::string(_e.what()).find(_error), std::string::npos)
      << _e.what();
  }
}

//////////////////////////////////////////////////
/// \brief Set the directory for temporary files.
/// \param[in] _path The directory.
void SetTempDirectory(const std::string &_path)
{
  for (const auto &name : {"TMPDIR", "TMP", "TEMP"})
    ASSERT_TRUE(utils::setenv(name, _path));
}

//////////////////////////////////////////////////
TEST(TransportPlugin, NoLibrary)
{
  ExpectError("missing", "no transport plugin");
}

//////////////////////////////////////////////////
TEST(TransportPlugin, NotAPlugin)
{
  // The library gz-transport-parameters.
  ExpectError("parameters", "no transport plugin");
}

//////////////////////////////////////////////////
TEST(TransportPlugin, Errors)
{
  // The loopback plugin works in the temporary directory.
  const std::string directory = testing::TempDir() + "transportPlugin_test";
  std::filesystem::remove_all(directory);
  SetTempDirectory(directory);
  ExpectError("loopback", "failed to start");

  // It can be used once the reason is gone.
  std::filesystem::create_directory(directory);

  // Plugins have no authentication. This warns who asked for it.
  ASSERT_TRUE(utils::setenv("GZ_TRANSPORT_USERNAME", "user"));
  ASSERT_TRUE(utils::setenv("GZ_TRANSPORT_PASSWORD", "pass"));
  testing::internal::CaptureStderr();
  transport::Node node;
  EXPECT_NE(testing::internal::GetCapturedStderr().find(
    "GZ_TRANSPORT_PASSWORD"), std::string::npos);

  std::function<void(const msgs::Int32 &)> onMessage =
    [](const msgs::Int32 &) {};
  std::function<bool(const msgs::Int32 &, msgs::Int32 &)> onRequest =
    [](const msgs::Int32 &, msgs::Int32 &) { return true; };
  EXPECT_TRUE(node.Advertise<msgs::Int32>("/good"));
  EXPECT_TRUE(node.Advertise("/good", onRequest));
  EXPECT_TRUE(node.Subscribe("/good", onMessage));

  // The user is told about the errors of the plugin.
  std::filesystem::remove_all(directory);
  EXPECT_FALSE(node.Advertise<msgs::Int32>("/bad"));
  EXPECT_FALSE(node.Advertise("/bad", onRequest));
  EXPECT_FALSE(node.Subscribe("/bad", onMessage));

  // What stays in this process does not need the plugin.
  transport::AdvertiseMessageOptions messageOptions;
  messageOptions.SetScope(transport::Scope_t::PROCESS);
  EXPECT_TRUE(node.Advertise<msgs::Int32>("/process", messageOptions));
  transport::AdvertiseServiceOptions serviceOptions;
  serviceOptions.SetScope(transport::Scope_t::PROCESS);
  EXPECT_TRUE(node.Advertise("/process", onRequest, serviceOptions));
}
