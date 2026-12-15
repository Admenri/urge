// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Admenri Adev <admenri0504@gmail.com>.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <algorithm>
#include <cstddef>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/network/network.h"

namespace urge {

class WebSocketImpl {
 public:
  virtual ~WebSocketImpl() = default;

  WebSocketImpl(const WebSocketImpl&) = delete;
  WebSocketImpl& operator=(const WebSocketImpl&) = delete;

  virtual void Poll(WebSocket& self) = 0;
  virtual void Swap() = 0;
  virtual void SetMaxEvents(int32_t max_events) = 0;

  virtual RefPtr<NetworkEvent> NextEvent() = 0;
  virtual int32_t Pending() = 0;

  virtual void Send(const std::string& data) = 0;
  virtual void SendPing(const std::string& data) = 0;
  virtual void Close(int32_t code, const std::string& reason) = 0;

 protected:
  using EventQueue = std::deque<RefPtr<NetworkEvent>>;

  static constexpr size_t kMaxMessageBytes = 16 * 1024 * 1024;
  static constexpr size_t kMaxQueuedEventBytes = 32 * 1024 * 1024;
  static constexpr size_t kMaxQueuedSendBytes = 16 * 1024 * 1024;
  static constexpr const char* kSendBudgetError =
      "the websocket send buffer has reached its limit";
  static constexpr const char* kReceiveBudgetError =
      "the websocket message exceeded the receive size limit";

  static void CountDropped(int32_t& dropped) {
    if (dropped < std::numeric_limits<int32_t>::max())
      ++dropped;
  }

  static void QueueEvent(EventQueue& ready,
                         EventQueue& incoming,
                         RefPtr<NetworkEvent> event,
                         int32_t max_events,
                         size_t& event_bytes,
                         int32_t& dropped) {
    // The payload stays alive if Ruby retains an event after popping it.
    if (!event->data_.empty())
      event->data_memory_.Set(event->data_.capacity());
    event_bytes += PayloadBytes(*event);
    incoming.push_back(std::move(event));
    LimitEvents(ready, incoming, max_events, event_bytes, dropped);
  }

  static RefPtr<NetworkEvent> PopEvent(EventQueue& ready, size_t& event_bytes) {
    if (ready.empty())
      return nullptr;

    auto event = std::move(ready.front());
    ready.pop_front();
    event_bytes -= PayloadBytes(*event);
    return event;
  }

  // Ready events are older than incoming events. Preserve terminal events.
  static void LimitEvents(EventQueue& ready,
                          EventQueue& incoming,
                          int32_t max_events,
                          size_t& event_bytes,
                          int32_t& dropped) {
    auto discard = [&event_bytes](EventQueue& queue) {
      auto it = std::find_if(queue.begin(), queue.end(),
                             [](const RefPtr<NetworkEvent>& event) {
                               return event->type_ != NetworkEvent::Close &&
                                      event->type_ != NetworkEvent::Error;
                             });
      if (it == queue.end())
        return false;
      event_bytes -= PayloadBytes(**it);
      queue.erase(it);
      return true;
    };
    const size_t limit = static_cast<size_t>(std::max(max_events, 1));
    while (ready.size() + incoming.size() > limit ||
           event_bytes > kMaxQueuedEventBytes) {
      if (!discard(ready) && !discard(incoming))
        break;
      CountDropped(dropped);
    }
  }

  WebSocketImpl() = default;

 private:
  static size_t PayloadBytes(const NetworkEvent& event) {
    if (event.type_ != NetworkEvent::Message)
      return 0;
    return sizeof(NetworkEvent) + sizeof(RefPtr<NetworkEvent>) +
           event.data_.capacity();
  }
};

class FetchImpl {
 public:
  virtual ~FetchImpl() = default;

  FetchImpl(const FetchImpl&) = delete;
  FetchImpl& operator=(const FetchImpl&) = delete;

  virtual void Poll(Fetch& self) = 0;
  virtual void Start() = 0;
  virtual void Abort() = 0;

 protected:
  static constexpr size_t kMaxResponseBytes = 64 * 1024 * 1024;
  static constexpr const char* kResponseBudgetError =
      "the fetch response exceeded the size limit";

  static void PublishBody(Fetch& self, std::string body) {
    self.body_ = std::move(body);
    self.body_memory_.Set(self.body_.empty() ? 0 : self.body_.capacity());
  }

  FetchImpl() = default;
};

class NetworkBackend {
 public:
  virtual ~NetworkBackend() = default;

  NetworkBackend(const NetworkBackend&) = delete;
  NetworkBackend& operator=(const NetworkBackend&) = delete;

  virtual void GlobalInit() = 0;
  virtual void GlobalCleanup() = 0;

  virtual void Update() = 0;

  virtual void SetMaxEvents(int32_t max_events) = 0;

  virtual std::unique_ptr<WebSocketImpl> CreateWebSocketImpl(
      const std::string& url,
      const std::vector<std::string>& protocols,
      int32_t timeout) = 0;
  virtual std::unique_ptr<FetchImpl> CreateFetchImpl(
      std::string url,
      std::string method,
      std::string body,
      std::vector<std::string> headers,
      int32_t timeout) = 0;

  virtual void CloseAll() = 0;

  virtual void Untrack(WebSocketImpl* impl) = 0;

 protected:
  NetworkBackend() = default;
};

std::unique_ptr<NetworkBackend> CreateNetworkBackend();

}  // namespace urge
