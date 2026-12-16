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

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <zmq.hpp>
#include <zmq_addon.hpp>

#include <gz/plugin/Register.hh>

#include "gz/transport/Helpers.hh"
#include "gz/transport/TransportPlugin.hh"
#include "gz/transport/TransportTypes.hh"

namespace fs = std::filesystem;
using namespace gz::transport;
using namespace std::chrono_literals;
using Kind = TransportEntity::Kind;

/// \brief Orders the entities of a process.
struct EntityLess
{
  bool operator()(const TransportEntity &_a, const TransportEntity &_b) const
  {
    return
      std::tie(_a.kind, _a.name, _a.nodeUuid, _a.type, _a.responseType) <
      std::tie(_b.kind, _b.name, _b.nodeUuid, _b.type, _b.responseType);
  }
};

/// \brief The entities of a process.
using Entities = std::set<TransportEntity, EntityLess>;

/// \brief A transport between the processes of one user on one machine. It
/// tests the plugin interface, and shows how to implement it.
///
/// Each process writes its address and its entities to a file in a shared
/// directory. The others read it, and send their data to that address.
class LoopbackTransport : public TransportPlugin
{
  /// \brief A process, including this one.
  private: struct Process
  {
    /// \brief Sends to the process.
    zmq::socket_t socket;

    /// \brief What it offers and wants.
    Entities entities;
  };

  /// \brief A topic publisher.
  private: class Publisher : public TransportPublisher
  {
    /// \brief Constructor.
    public: Publisher(LoopbackTransport &_transport,
                      const TransportEntity &_entity)
      : transport(_transport), entity(_entity)
    {
    }

    // Documentation inherited.
    public: ~Publisher() override
    {
      this->transport.Change([&](auto &_own) { _own.erase(this->entity); });
    }

    // Documentation inherited.
    public: bool Publish(const std::string &_type, std::size_t _size,
      const std::function<bool(char *)> &_write) override
    {
      std::string data(_size, '\0');
      if (!_write(data.data()))
        return false;

      TransportEntity subscriber{
        Kind::SUBSCRIBER, this->entity.name, "", "", _type, ""};
      TransportEntity generic = subscriber;
      generic.type = kGenericMessageType;

      std::lock_guard<std::mutex> lock(this->transport.mutex);
      for (auto &[uuid, process] : this->transport.processes)
      {
        if (uuid != this->transport.processUuid &&
            (process.entities.count(subscriber) ||
             process.entities.count(generic)))
        {
          Send(process, {"message", this->entity.name, _type, data});
        }
      }
      return true;
    }

    /// \brief The transport.
    private: LoopbackTransport &transport;

    /// \brief The publisher as the other processes see it.
    private: const TransportEntity entity;
  };

  // Documentation inherited.
  public: bool Init(const std::string &_processUuid,
                    TransportHost &_host) override
  {
    this->processUuid = _processUuid;
    this->host = &_host;
    this->receiver.set(zmq::sockopt::rcvtimeo, 10);
    this->receiver.bind("tcp://127.0.0.1:*");
    this->address = this->receiver.get(zmq::sockopt::last_endpoint);

    std::error_code error;
    this->directory = fs::temp_directory_path(error);
    if (error)
      return false;
    this->directory /= "gz-transport-loopback";
    fs::create_directory(this->directory, error);
    if (!this->Change([](auto &) {}))
      return false;
    this->Discover();

    this->thread = std::thread(&LoopbackTransport::Run, this);
    static LoopbackTransport *self;
    self = this;
    std::atexit([] { self->Exit(); });
    return true;
  }

  // Documentation inherited.
  public: std::unique_ptr<TransportPublisher> Advertise(
    const std::string &_topic, const std::string &_type,
    const std::string &_nodeUuid) override
  {
    const TransportEntity entity{
      Kind::PUBLISHER, _topic, this->processUuid, _nodeUuid, _type, ""};
    if (!this->Change([&](auto &_own) { _own.insert(entity); }))
      return nullptr;
    return std::make_unique<Publisher>(*this, entity);
  }

  // Documentation inherited.
  public: bool Subscribe(const std::string &_topic,
                         const std::set<std::string> &_types) override
  {
    return this->Change([&](auto &_own)
    {
      Erase(_own, Kind::SUBSCRIBER, _topic, "");
      for (const auto &type : _types)
      {
        _own.insert(
          {Kind::SUBSCRIBER, _topic, this->processUuid, "", type, ""});
      }
    });
  }

  // Documentation inherited.
  public: bool AdvertiseService(const std::string &_service,
    const std::string &_requestType, const std::string &_responseType,
    const std::string &_nodeUuid) override
  {
    return this->Change([&](auto &_own)
    {
      _own.insert({Kind::SERVICE, _service, this->processUuid, _nodeUuid,
        _requestType, _responseType});
    });
  }

  // Documentation inherited.
  public: void UnadvertiseService(const std::string &_service,
                                  const std::string &_nodeUuid) override
  {
    this->Change([&](auto &_own)
    {
      Erase(_own, Kind::SERVICE, _service, _nodeUuid);
    });
  }

  // Documentation inherited.
  public: bool SendRequest(const TransportRequest &_request) override
  {
    std::lock_guard<std::mutex> lock(this->mutex);
    for (auto &[uuid, process] : this->processes)
    {
      for (const auto &entity : process.entities)
      {
        if (uuid != this->processUuid && entity.kind == Kind::SERVICE &&
            entity.name == _request.service &&
            entity.type == _request.requestType &&
            entity.responseType == _request.responseType)
        {
          Send(process, {"request", this->processUuid, _request.service,
            _request.requestType, _request.responseType, _request.nodeUuid,
            _request.requestUuid, _request.data});
          return true;
        }
      }
    }
    return false;
  }

  /// \brief Remove entities.
  private: static void Erase(Entities &_entities, Kind _kind,
    const std::string &_name, const std::string &_nodeUuid)
  {
    for (auto it = _entities.begin(); it != _entities.end();)
    {
      if (it->kind == _kind && it->name == _name && it->nodeUuid == _nodeUuid)
        it = _entities.erase(it);
      else
        ++it;
    }
  }

  /// \brief Send a message, see Receive(). The caller holds the mutex.
  private: static void Send(Process &_process,
                            const std::vector<std::string> &_parts)
  {
    std::vector<zmq::const_buffer> buffers;
    for (const auto &part : _parts)
      buffers.push_back(zmq::buffer(part));
    zmq::send_multipart(_process.socket, buffers);
  }

  /// \brief Change the entities of this process, and write its file.
  /// \return True on success.
  private: bool Change(const std::function<void(Entities &)> &_change)
  {
    std::lock_guard<std::mutex> lock(this->mutex);
    _change(this->own);
    // The file belongs to the parent of a forked child.
    if (this->exit || getProcessId() != this->pid)
      return true;

    // Rename, so that nobody reads an incomplete file.
    const fs::path file = this->directory / this->processUuid;
    const fs::path incomplete = file.string() + ".incomplete";
    std::ofstream out(incomplete);
    out << this->address << '\n';
    for (const auto &entity : this->own)
    {
      out << static_cast<int>(entity.kind) << '\t' << entity.name << '\t'
          << entity.nodeUuid << '\t' << entity.type << '\t'
          << entity.responseType << '\n';
    }
    out.close();
    std::error_code error;
    fs::rename(incomplete, file, error);
    return !error;
  }

  /// \brief Read the files of all processes, and report what changed.
  private: void Discover()
  {
    std::vector<std::pair<TransportEntity, bool>> changes;
    const auto compare = [&](const Entities &_old, const Entities &_new)
    {
      for (const auto &entity : _old)
        if (!_new.count(entity))
          changes.emplace_back(entity, false);
      for (const auto &entity : _new)
        if (!_old.count(entity))
          changes.emplace_back(entity, true);
    };

    std::unique_lock<std::mutex> lock(this->mutex);
    std::map<std::string, Process> old = std::move(this->processes);
    this->processes.clear();
    std::error_code error;
    for (const auto &entry : fs::directory_iterator(this->directory, error))
    {
      // A process that crashed leaves its file.
      const auto time = entry.last_write_time(error);
      if (!error && fs::file_time_type::clock::now() - time > 5s)
        fs::remove(entry, error);

      const std::string uuid = entry.path().filename().string();
      std::ifstream file(entry.path());
      std::string line;
      if (entry.path().has_extension() || !std::getline(file, line))
        continue;

      Process &process = this->processes[uuid];
      process = std::move(old[uuid]);
      old.erase(uuid);
      if (!process.socket)
      {
        process.socket = zmq::socket_t(this->context, ZMQ_PUSH);
        process.socket.set(zmq::sockopt::sndhwm, 0);
        process.socket.set(zmq::sockopt::linger, 1000);
        process.socket.connect(line);
      }

      Entities entities;
      while (std::getline(file, line))
      {
        std::istringstream fields(line);
        TransportEntity entity;
        entity.processUuid = uuid;
        std::string kind;
        for (auto field : {&kind, &entity.name, &entity.nodeUuid, &entity.type,
                           &entity.responseType})
        {
          std::getline(fields, *field, '\t');
        }
        entity.kind = static_cast<Kind>(std::stoi(kind));
        entities.insert(entity);
      }
      compare(process.entities, entities);
      process.entities = std::move(entities);
    }
    for (const auto &[uuid, process] : old)
      compare(process.entities, {});
    lock.unlock();

    // Without the lock, because this can run user callbacks.
    for (const auto &[entity, alive] : changes)
      this->host->OnEntity(entity, alive);
  }

  /// \brief Handle a message of Send().
  private: void Receive(const std::vector<std::string> &_parts)
  {
    if (_parts[0] == "message")
    {
      this->host->OnMessage(
        _parts[1], _parts[2], _parts[3].data(), _parts[3].size());
    }
    else if (_parts[0] == "response")
    {
      this->host->OnResponse(
        _parts[1], _parts[2], _parts[3], _parts[4], _parts[5] == "1");
    }
    else if (_parts[0] == "exit")
    {
      this->Discover();
    }
    else
    {
      std::string response;
      const bool result = this->host->OnRequest({_parts[2], _parts[3],
        _parts[4], _parts[5], _parts[6], _parts[7]}, response);

      // The other process can be too new to be known.
      this->Discover();
      std::lock_guard<std::mutex> lock(this->mutex);
      const auto process = this->processes.find(_parts[1]);
      if (process != this->processes.end())
      {
        Send(process->second, {"response", _parts[2], _parts[5], _parts[6],
          response, result ? "1" : "0"});
      }
    }
  }

  /// \brief Receive and discover until the process exits.
  private: void Run()
  {
    auto nextDiscovery = std::chrono::steady_clock::now();
    auto nextAlive = nextDiscovery;
    while (!this->exit)
    {
      std::vector<zmq::message_t> messages;
      if (zmq::recv_multipart(this->receiver, std::back_inserter(messages)))
      {
        std::vector<std::string> parts;
        for (const auto &message : messages)
          parts.push_back(message.to_string());
        this->Receive(parts);
      }

      const auto now = std::chrono::steady_clock::now();
      if (now >= nextDiscovery)
      {
        this->Discover();
        nextDiscovery = now + 10ms;
      }
      if (now >= nextAlive)
      {
        this->Change([](auto &) {});
        nextAlive = now + 1s;
      }
    }
  }

  /// \brief Send what is left, and leave.
  private: void Exit()
  {
    if (getProcessId() != this->pid)
      return;

    this->exit = true;
    // A user callback can call exit() in this thread.
    if (std::this_thread::get_id() != this->thread.get_id())
      this->thread.join();
    std::lock_guard<std::mutex> lock(this->mutex);
    std::error_code error;
    fs::remove(this->directory / this->processUuid, error);
    // Do not let the others wait for their next look at the files.
    for (auto &[uuid, process] : this->processes)
    {
      if (uuid != this->processUuid)
        Send(process, {"exit"});
    }
    this->processes.clear();
    this->receiver.close();
    this->context.close();
  }

  /// \brief ID of this process.
  private: const unsigned int pid = getProcessId();

  /// \brief UUID of this process.
  private: std::string processUuid;

  /// \brief Gazebo Transport.
  private: TransportHost *host = nullptr;

  /// \brief Where each process has a file, named after its UUID.
  private: fs::path directory;

  /// \brief Protects own, processes and their sockets.
  private: std::mutex mutex;

  /// \brief The entities of this process.
  private: Entities own;

  /// \brief ZeroMQ context.
  private: zmq::context_t context;

  /// \brief Receives from the other processes.
  private: zmq::socket_t receiver{context, ZMQ_PULL};

  /// \brief Address of receiver.
  private: std::string address;

  /// \brief All processes by UUID.
  private: std::map<std::string, Process> processes;

  /// \brief Runs Run().
  private: std::thread thread;

  /// \brief True when this process exits.
  private: std::atomic<bool> exit{false};
};

GZ_ADD_PLUGIN(LoopbackTransport, TransportPlugin)
