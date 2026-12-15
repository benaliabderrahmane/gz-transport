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
#ifndef GZ_TRANSPORT_TEST_FAKETRANSPORTPLUGIN_HH_
#define GZ_TRANSPORT_TEST_FAKETRANSPORTPLUGIN_HH_

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "gz/transport/TransportPlugin.hh"

/// \brief A message given to publish().
struct FakeMessage
{
  std::string topic;
  std::string type;
  std::string data;
  bool loaned;
};

/// \brief A request given to send_request(), or a response given to
/// send_response().
struct FakeCall
{
  std::string service;
  std::string nodeUuid;
  std::string requestUuid;
  std::string replyTo;
  std::string data;
  bool result;
};

/// \brief What the fake plugin was asked to do, and how it should answer.
/// It moves no data: the test plays the other processes.
struct FakeState
{
  std::mutex mutex;
  std::string processUuid;
  const gz_transport_host *host = nullptr;

  std::vector<FakeMessage> published;
  std::vector<FakeCall> requests;
  std::vector<FakeCall> responses;
  std::map<std::string, std::vector<std::string>> subscriptions;
  std::vector<std::string> publishers;
  std::vector<std::string> services;

  /// \brief Make loan() return memory.
  bool loans = false;
  int returnedLoans = 0;

  /// \brief Make send_request() find a responder.
  bool responder = false;

  /// \brief Make advertise_service() fail.
  bool refuseServices = false;
};

/// \brief Exported by the fake plugin next to gz_transport_plugin_get().
using FakeStateGet = FakeState *(*)();

#endif
