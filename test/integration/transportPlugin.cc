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

#include <dlfcn.h>

#include <gz/msgs/empty.pb.h>
#include <gz/msgs/int32.pb.h>
#include <gz/msgs/stringmsg.pb.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <gz/utils/Environment.hh>

#include "gtest/gtest.h"
#include "gz/transport/Exception.hh"
#include "gz/transport/Node.hh"
#include "gz/transport/log/Recorder.hh"

#include "fakeTransportPlugin.hh"

using namespace gz;
using namespace std::chrono_literals;

namespace
{
constexpr const char *kImplementation = "GZ_TRANSPORT_IMPLEMENTATION";
constexpr const char *kInt32 = "gz.msgs.Int32";
constexpr const char *kString = "gz.msgs.StringMsg";
constexpr const char *kOther = "other-process";

/// \brief Wait until a condition is true, at most five seconds.
template <typename Condition>
bool WaitFor(Condition _condition)
{
  for (int i = 0; i < 500 && !_condition(); ++i)
    std::this_thread::sleep_for(10ms);
  return _condition();
}

std::string Full(const std::string &_name)
{
  return "@/plugin_test@" + _name;
}
}  // namespace

//////////////////////////////////////////////////
/// \brief Every test shares one NodeShared, and therefore one fake plugin.
class TransportPluginTest : public testing::Test
{
  protected: void SetUp() override
  {
    utils::setenv("GZ_PARTITION", "plugin_test");
    utils::setenv(kImplementation, "fake");
    transport::Node node;
    void *library = dlopen("libgz-transport-fake.so", RTLD_NOW | RTLD_NOLOAD);
    ASSERT_NE(nullptr, library) << "The library was not loaded by the node";
    auto get = reinterpret_cast<FakeStateGet>(
      dlsym(library, "fake_state_get"));
    ASSERT_NE(nullptr, get);
    this->fake = get();
    ASSERT_NE(nullptr, this->fake->host);
    std::lock_guard<std::mutex> lock(this->fake->mutex);
    this->fake->published.clear();
    this->fake->requests.clear();
    this->fake->responses.clear();
    this->fake->loans = false;
    this->fake->returnedLoans = 0;
    this->fake->responder = false;
    this->fake->refuseServices = false;
  }

  /// \brief Report an entity, from another thread as a real plugin does.
  protected: void Entity(gz_transport_entity_kind _kind,
    const std::string &_name, const std::string &_type, bool _alive,
    const std::string &_responseType = "",
    const std::string &_process = kOther)
  {
    std::thread([&]
    {
      const gz_transport_entity entity{static_cast<uint32_t>(_kind),
        _name.c_str(), _process.c_str(),
        _kind == GZ_TRANSPORT_SUBSCRIBER ? "" : "other-node", _type.c_str(),
        _responseType.c_str()};
      this->fake->host->on_entity(this->fake->host->context, &entity, _alive);
    }).join();
  }

  /// \brief Deliver a message from another process.
  protected: void Message(const std::string &_topic, const std::string &_type,
    const std::string &_data)
  {
    std::thread([&]
    {
      this->fake->host->on_message(this->fake->host->context, _topic.c_str(),
        _type.c_str(), _data.data(), _data.size());
    }).join();
  }

  protected: std::size_t Count(const std::vector<FakeCall> &_calls)
  {
    std::lock_guard<std::mutex> lock(this->fake->mutex);
    return _calls.size();
  }

  protected: FakeState *fake = nullptr;
};

//////////////////////////////////////////////////
/// \brief A plugin that cannot be used is an error: falling back to another
/// implementation would silently separate this process from the others. This
/// runs first because a process keeps its first working implementation.
TEST(TransportPluginLoadTest, Refused)
{
  for (const std::string name : {"missing", "badversion", "noentry",
      "../fake", "fake.so", "a/b"})
  {
    utils::setenv(kImplementation, name);
    EXPECT_THROW(transport::Node node, transport::Exception) << name;
  }
}

//////////////////////////////////////////////////
/// \brief Plugins have no authentication: say so to who asked for it. This is
/// the first test that starts the plugin, which happens once per process.
TEST(TransportPluginLoadTest, CredentialsIgnored)
{
  utils::setenv(kImplementation, "fake");
  utils::setenv("GZ_TRANSPORT_USERNAME", "user");
  utils::setenv("GZ_TRANSPORT_PASSWORD", "pass");
  testing::internal::CaptureStderr();
  {
    transport::Node node;
  }
  EXPECT_NE(std::string::npos, testing::internal::GetCapturedStderr().find(
    "GZ_TRANSPORT_USERNAME"));
  utils::unsetenv("GZ_TRANSPORT_USERNAME");
  utils::unsetenv("GZ_TRANSPORT_PASSWORD");
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, Selected)
{
  EXPECT_EQ("fake", transport::NodeShared::Instance()->GzImplementation());
  EXPECT_EQ(transport::NodeShared::Instance()->pUuid,
    this->fake->processUuid);
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, PublishToOtherProcesses)
{
  transport::Node node;
  auto publisher = node.Advertise<msgs::Int32>("/out");
  ASSERT_TRUE(publisher);
  EXPECT_FALSE(publisher.HasConnections());

  msgs::Int32 msg;
  msg.set_data(42);

  // Nobody listens: the message is not serialized for the plugin.
  EXPECT_TRUE(publisher.Publish(msg));
  EXPECT_TRUE(this->fake->published.empty());

  // A subscriber of another type does not count.
  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/out"), kString, true);
  EXPECT_FALSE(publisher.HasConnections());

  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/out"), kInt32, true);
  EXPECT_TRUE(publisher.HasConnections());
  EXPECT_TRUE(publisher.Publish(msg));
  ASSERT_EQ(1u, this->fake->published.size());
  EXPECT_EQ(Full("/out"), this->fake->published[0].topic);
  EXPECT_EQ(kInt32, this->fake->published[0].type);
  EXPECT_EQ(msg.SerializeAsString(), this->fake->published[0].data);
  EXPECT_FALSE(this->fake->published[0].loaned);

  // The plugin can provide the memory.
  this->fake->loans = true;
  EXPECT_TRUE(publisher.Publish(msg));
  ASSERT_EQ(2u, this->fake->published.size());
  EXPECT_EQ(msg.SerializeAsString(), this->fake->published[1].data);
  EXPECT_TRUE(this->fake->published[1].loaned);

  // One of the two types leaves, then the other.
  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/out"), kString, false);
  EXPECT_TRUE(publisher.HasConnections());
  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/out"), kInt32, false);
  EXPECT_FALSE(publisher.HasConnections());

  EXPECT_EQ(1u, this->fake->publishers.size());
  publisher = transport::Node::Publisher();
  EXPECT_TRUE(this->fake->publishers.empty());
}

//////////////////////////////////////////////////
/// \brief A generic publisher passes the type of each message.
TEST_F(TransportPluginTest, PublishRaw)
{
  transport::Node node;
  auto publisher = node.Advertise("/raw", transport::kGenericMessageType);
  ASSERT_TRUE(publisher);
  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/raw"), kInt32, true);

  EXPECT_TRUE(publisher.PublishRaw("bytes", kInt32));
  ASSERT_EQ(1u, this->fake->published.size());
  EXPECT_EQ(kInt32, this->fake->published[0].type);
  EXPECT_EQ("bytes", this->fake->published[0].data);
}

//////////////////////////////////////////////////
/// \brief A topic limited to the process never reaches the plugin.
TEST_F(TransportPluginTest, ProcessScope)
{
  transport::Node node;
  transport::AdvertiseMessageOptions options;
  options.SetScope(transport::Scope_t::PROCESS);
  auto publisher = node.Advertise<msgs::Int32>("/local", options);
  ASSERT_TRUE(publisher);
  EXPECT_TRUE(this->fake->publishers.empty());

  std::atomic<int> received{0};
  std::function<void(const msgs::Int32 &)> cb =
    [&](const msgs::Int32 &_msg) { received = _msg.data(); };
  ASSERT_TRUE(node.Subscribe("/local", cb));
  this->Entity(GZ_TRANSPORT_SUBSCRIBER, Full("/local"), kInt32, true);

  msgs::Int32 msg;
  msg.set_data(5);
  EXPECT_TRUE(publisher.Publish(msg));
  EXPECT_TRUE(WaitFor([&] { return received == 5; }));
  EXPECT_TRUE(this->fake->published.empty());
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, Receive)
{
  transport::Node node1;
  transport::Node node2;
  int data = 0;
  std::string text;
  std::function<void(const msgs::Int32 &)> onInt =
    [&](const msgs::Int32 &_msg) { data = _msg.data(); };
  std::function<void(const msgs::StringMsg &)> onString =
    [&](const msgs::StringMsg &_msg) { text = _msg.data(); };

  ASSERT_TRUE(node1.Subscribe("/in", onInt));
  EXPECT_EQ(std::vector<std::string>{kInt32},
    this->fake->subscriptions[Full("/in")]);
  ASSERT_TRUE(node2.Subscribe("/in", onString));
  EXPECT_EQ((std::vector<std::string>{kInt32, kString}),
    this->fake->subscriptions[Full("/in")]);

  msgs::Int32 msg;
  msg.set_data(7);
  this->Message(Full("/in"), kInt32, msg.SerializeAsString());
  EXPECT_EQ(7, data);
  EXPECT_TRUE(text.empty());

  EXPECT_TRUE(node1.Unsubscribe("/in"));
  EXPECT_EQ(std::vector<std::string>{kString},
    this->fake->subscriptions[Full("/in")]);
  EXPECT_TRUE(node2.Unsubscribe("/in"));
  EXPECT_EQ(0u, this->fake->subscriptions.count(Full("/in")));
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, TopicAndServiceLists)
{
  transport::Node node;
  this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/remote_topic"), kInt32, true);
  this->Entity(GZ_TRANSPORT_SERVICE, Full("/remote_service"), kInt32, true,
    kString);

  std::vector<std::string> names;
  node.TopicList(names);
  EXPECT_NE(names.end(),
    std::find(names.begin(), names.end(), "/remote_topic"));
  node.ServiceList(names);
  EXPECT_NE(names.end(),
    std::find(names.begin(), names.end(), "/remote_service"));

  std::vector<transport::MessagePublisher> publishers;
  std::vector<transport::MessagePublisher> subscribers;
  EXPECT_TRUE(node.TopicInfo("/remote_topic", publishers, subscribers));
  ASSERT_EQ(1u, publishers.size());
  EXPECT_EQ(kInt32, publishers[0].MsgTypeName());

  this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/remote_topic"), kInt32, false);
  this->Entity(GZ_TRANSPORT_SERVICE, Full("/remote_service"), kInt32, false,
    kString);
  node.TopicList(names);
  EXPECT_EQ(names.end(),
    std::find(names.begin(), names.end(), "/remote_topic"));
  node.ServiceList(names);
  EXPECT_EQ(names.end(),
    std::find(names.begin(), names.end(), "/remote_service"));
}

//////////////////////////////////////////////////
/// \brief Reports about this process change nothing: a late one would bring
/// back a topic that is gone.
TEST_F(TransportPluginTest, OwnEntitiesIgnored)
{
  transport::Node node;
  this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/own"), kInt32, true, "",
    this->fake->processUuid);
  std::vector<std::string> names;
  node.TopicList(names);
  EXPECT_EQ(names.end(), std::find(names.begin(), names.end(), "/own"));
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, RequestAnswered)
{
  transport::Node node;
  this->fake->responder = true;

  std::thread other([&]
  {
    ASSERT_TRUE(WaitFor([&]
    {
      return this->Count(this->fake->requests) == 1;
    }));
    const FakeCall call = this->fake->requests[0];
    EXPECT_EQ(Full("/service"), call.service);
    msgs::StringMsg rep;
    rep.set_data("done");
    const std::string data = rep.SerializeAsString();
    this->fake->host->on_response(this->fake->host->context,
      call.service.c_str(), call.nodeUuid.c_str(), call.requestUuid.c_str(),
      true, data.data(), data.size());
    // Nobody waits for it any more.
    this->fake->host->on_response(this->fake->host->context,
      call.service.c_str(), call.nodeUuid.c_str(), call.requestUuid.c_str(),
      true, data.data(), data.size());
  });

  msgs::Int32 req;
  req.set_data(3);
  msgs::StringMsg rep;
  bool result = false;
  EXPECT_TRUE(node.Request("/service", req, 5000u, rep, result));
  other.join();
  EXPECT_TRUE(result);
  EXPECT_EQ("done", rep.data());
  EXPECT_EQ(req.SerializeAsString(), this->fake->requests[0].data);
}

//////////////////////////////////////////////////
/// \brief A request waits for a responder, also when no response is expected.
TEST_F(TransportPluginTest, RequestBeforeResponder)
{
  transport::Node node;
  msgs::Int32 req;
  req.set_data(9);
  EXPECT_TRUE(node.Request("/late", req));
  EXPECT_EQ(0u, this->Count(this->fake->requests));

  this->fake->responder = true;
  this->Entity(GZ_TRANSPORT_SERVICE, Full("/late"), kInt32, true,
    "gz.msgs.Empty");
  EXPECT_TRUE(WaitFor([&] { return this->Count(this->fake->requests) == 1; }));
  std::this_thread::sleep_for(100ms);
  EXPECT_EQ(1u, this->Count(this->fake->requests));
}

//////////////////////////////////////////////////
/// \brief A known responder that could not take the request gets it later,
/// without any news from the plugin.
TEST_F(TransportPluginTest, RequestTriedAgain)
{
  this->Entity(GZ_TRANSPORT_SERVICE, Full("/busy"), kInt32, true,
    "gz.msgs.Empty");
  transport::Node node;
  msgs::Int32 req;
  req.set_data(9);
  EXPECT_TRUE(node.Request("/busy", req));
  std::this_thread::sleep_for(100ms);
  EXPECT_EQ(0u, this->Count(this->fake->requests));

  this->fake->responder = true;
  EXPECT_TRUE(WaitFor([&] { return this->Count(this->fake->requests) == 1; }));
}

//////////////////////////////////////////////////
/// \brief A service of this process answers the requests made before it, also
/// when no other process can see it.
TEST_F(TransportPluginTest, RequestBeforeLocalResponder)
{
  transport::Node node;
  std::atomic<int> answer{0};
  std::function<void(const msgs::Int32 &, const bool)> onAnswer =
    [&](const msgs::Int32 &_rep, const bool _result)
    {
      answer = _result ? _rep.data() : -1;
    };
  msgs::Int32 req;
  req.set_data(20);
  EXPECT_TRUE(node.Request("/local", req, onAnswer));

  std::function<bool(const msgs::Int32 &, msgs::Int32 &)> service =
    [](const msgs::Int32 &_req, msgs::Int32 &_rep)
    {
      _rep.set_data(_req.data() + 1);
      return true;
    };
  transport::AdvertiseServiceOptions options;
  options.SetScope(transport::Scope_t::PROCESS);
  transport::Node responder;
  EXPECT_TRUE(responder.Advertise("/local", service, options));
  EXPECT_TRUE(WaitFor([&] { return answer == 21; }));
  EXPECT_TRUE(this->fake->services.empty());
}

//////////////////////////////////////////////////
/// \brief A service that the plugin refused can be advertised again.
TEST_F(TransportPluginTest, ServiceRefused)
{
  transport::Node node;
  std::function<bool(const msgs::Int32 &, msgs::Int32 &)> cb =
    [](const msgs::Int32 &, msgs::Int32 &) { return true; };
  this->fake->refuseServices = true;
  EXPECT_FALSE(node.Advertise("/refused", cb));
  std::vector<std::string> services;
  node.ServiceList(services);
  EXPECT_EQ(0, std::count(services.begin(), services.end(), "/refused"));

  this->fake->refuseServices = false;
  EXPECT_TRUE(node.Advertise("/refused", cb));
}

//////////////////////////////////////////////////
TEST_F(TransportPluginTest, ServiceOffered)
{
  transport::Node node;
  std::function<bool(const msgs::Int32 &, msgs::StringMsg &)> cb =
    [](const msgs::Int32 &_req, msgs::StringMsg &_rep)
    {
      _rep.set_data(std::to_string(_req.data()));
      return true;
    };
  ASSERT_TRUE(node.Advertise("/offered", cb));
  EXPECT_EQ(std::vector<std::string>{Full("/offered")}, this->fake->services);

  msgs::Int32 req;
  req.set_data(12);
  const std::string data = req.SerializeAsString();
  const std::string service = Full("/offered");
  gz_transport_request request{service.c_str(), kInt32, kString, "n", "r",
    "return address", data.data(), data.size()};
  this->fake->host->on_request(this->fake->host->context, &request);
  ASSERT_EQ(1u, this->fake->responses.size());
  const FakeCall &call = this->fake->responses[0];
  EXPECT_EQ("return address", call.replyTo);
  EXPECT_EQ("r", call.requestUuid);
  EXPECT_TRUE(call.result);
  msgs::StringMsg rep;
  EXPECT_TRUE(rep.ParseFromString(call.data));
  EXPECT_EQ("12", rep.data());

  // Other types, then no service at all: no response.
  request.response_type = kInt32;
  this->fake->host->on_request(this->fake->host->context, &request);
  EXPECT_TRUE(node.UnadvertiseSrv("/offered"));
  EXPECT_TRUE(this->fake->services.empty());
  request.response_type = kString;
  this->fake->host->on_request(this->fake->host->context, &request);
  EXPECT_EQ(1u, this->fake->responses.size());
}

//////////////////////////////////////////////////
/// \brief The recorder finds topics that appear after it, from this process
/// and from others.
TEST_F(TransportPluginTest, Recorder)
{
  const std::string own = this->fake->processUuid;
  {
    transport::log::Recorder recorder;
    EXPECT_EQ(0, recorder.AddTopic(std::regex("/rec.*")));
    this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/rec1"), kInt32, true);
    this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/rec2"), kInt32, true, "", own);
    EXPECT_EQ(1u, this->fake->subscriptions.count(Full("/rec1")));
    EXPECT_EQ(1u, this->fake->subscriptions.count(Full("/rec2")));
  }
  // The recorder is gone: this must not call it.
  this->Entity(GZ_TRANSPORT_PUBLISHER, Full("/rec3"), kInt32, true);
  EXPECT_EQ(0u, this->fake->subscriptions.count(Full("/rec3")));
}
