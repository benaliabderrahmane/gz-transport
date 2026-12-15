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
// A transport plugin for the tests. See fakeTransportPlugin.hh.

#include "fakeTransportPlugin.hh"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace
{
struct Publisher
{
  std::string topic;
  std::string type;
  std::vector<char> memory;
};

FakeState *State(void *_self)
{
  return static_cast<FakeState *>(_self);
}

FakeState *Instance()
{
  static FakeState *state = new FakeState;
  return state;
}

void *Init(const char *_processUuid, const gz_transport_host *_host)
{
  Instance()->processUuid = _processUuid;
  Instance()->host = _host;
  return Instance();
}

void *AddPublisher(void *_self, const char *_topic, const char *_type,
  const char *)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  State(_self)->publishers.push_back(_topic);
  return new Publisher{_topic, _type, {}};
}

void RemovePublisher(void *_self, void *_publisher)
{
  auto publisher = static_cast<Publisher *>(_publisher);
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  auto &all = State(_self)->publishers;
  all.erase(std::find(all.begin(), all.end(), publisher->topic));
  delete publisher;
}

void *Loan(void *_self, void *_publisher, size_t _size)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  if (!State(_self)->loans)
    return nullptr;
  auto &memory = static_cast<Publisher *>(_publisher)->memory;
  memory.resize(_size + 1);
  return memory.data();
}

void ReturnLoan(void *_self, void *, void *)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  ++State(_self)->returnedLoans;
}

bool Publish(void *_self, void *_publisher, const char *_type,
  const void *_data, size_t _size)
{
  auto publisher = static_cast<Publisher *>(_publisher);
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  State(_self)->published.push_back({publisher->topic, _type,
    std::string(static_cast<const char *>(_data), _size),
    _data == publisher->memory.data()});
  return true;
}

bool SetSubscription(void *_self, const char *_topic,
  const char *const *_types, size_t _count)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  if (_count == 0)
    State(_self)->subscriptions.erase(_topic);
  else
    State(_self)->subscriptions[_topic].assign(_types, _types + _count);
  return true;
}

bool AdvertiseService(void *_self, const char *_service, const char *,
  const char *, const char *)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  if (State(_self)->refuseServices)
    return false;
  State(_self)->services.push_back(_service);
  return true;
}

void UnadvertiseService(void *_self, const char *_service, const char *)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  auto &all = State(_self)->services;
  all.erase(std::remove(all.begin(), all.end(), _service), all.end());
}

FakeCall Call(const gz_transport_request *_request, const void *_data,
  size_t _size, bool _result)
{
  return {_request->service, _request->node_uuid, _request->request_uuid,
    _request->reply_to, std::string(static_cast<const char *>(_data), _size),
    _result};
}

bool SendRequest(void *_self, const gz_transport_request *_request)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  if (!State(_self)->responder)
    return false;
  State(_self)->requests.push_back(
    Call(_request, _request->data, _request->size, true));
  return true;
}

bool SendResponse(void *_self, const gz_transport_request *_request,
  bool _result, const void *_data, size_t _size)
{
  std::lock_guard<std::mutex> lock(State(_self)->mutex);
  State(_self)->responses.push_back(Call(_request, _data, _size, _result));
  return true;
}

const gz_transport_plugin kPlugin = {FAKE_ABI_VERSION, Init, AddPublisher,
  RemovePublisher, Loan, ReturnLoan, Publish, SetSubscription,
  AdvertiseService, UnadvertiseService, SendRequest, SendResponse};
}  // namespace

EXPORT const gz_transport_plugin *gz_transport_plugin_get()
{
  return &kPlugin;
}

EXPORT FakeState *fake_state_get()
{
  return Instance();
}
