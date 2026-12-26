//    Copyright 2019-2025 namazso <admin@namazso.eu>
//    This file is part of OpenHashTab.
//
//    OpenHashTab is free software: you can redistribute it and/or modify
//    it under the terms of the GNU General Public License as published by
//    the Free Software Foundation, either version 3 of the License, or
//    (at your option) any later version.
//
//    OpenHashTab is distributed in the hope that it will be useful,
//    but WITHOUT ANY WARRANTY; without even the implied warranty of
//    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//    GNU General Public License for more details.
//
//    You should have received a copy of the GNU General Public License
//    along with OpenHashTab.  If not, see <https://www.gnu.org/licenses/>.
#pragma once
#include <HashAlgorithm.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace lazy {
  // Tri-state algorithm selection stored in Registry (compatible with legacy 0/1).
  enum class AlgoState : uint8_t {
    Hidden = 0, // Neither displayed nor computed
    Auto = 1,   // Displayed and computed automatically on open
    Lazy = 2,   // Displayed as placeholder; computed on click
  };

  inline AlgoState NormalizeAlgoState(uint8_t raw) {
    if (raw == 1)
      return AlgoState::Auto;
    if (raw == 2)
      return AlgoState::Lazy;
    return AlgoState::Hidden;
  }

  inline AlgoState NextAlgoState(AlgoState current) {
    switch (current) {
    case AlgoState::Hidden:
      return AlgoState::Auto;
    case AlgoState::Auto:
      return AlgoState::Lazy;
    case AlgoState::Lazy:
      return AlgoState::Hidden;
    }
    return AlgoState::Hidden;
  }

  enum class RowComputeState : uint8_t {
    Done = 0,
    Uncomputed = 1,
    Computing = 2,
    Error = 3,
  };

  inline bool IsExportable(RowComputeState state) {
    return state == RowComputeState::Done;
  }

  inline bool IsSortable(RowComputeState state) {
    return state != RowComputeState::Uncomputed && state != RowComputeState::Computing;
  }

  inline uint64_t MakeDigestKey(uint32_t file, HashAlgorithm::Id algorithm) {
    return (static_cast<uint64_t>(file) << 32) | static_cast<uint64_t>(algorithm);
  }

  struct LazyResult {
    uint32_t file{};
    HashAlgorithm::Id algorithm{};
    std::vector<uint8_t> digest;
    NTSTATUS status{};
  };

  // Encapsulates thread-safe result queue, atomic progress counters, and 50ms UI refresh timer.
  class LazyStreamState {
    std::mutex _mutex;
    std::deque<LazyResult> _queue;
    std::atomic<uint64_t> _bytes_read{0};
    std::atomic<uint64_t> _bytes_total{0};
    std::atomic<size_t> _active_tasks{0};
    std::atomic<bool> _cancelled{false};
    bool _timer_running{};

  public:
    static constexpr UINT_PTR k_timer_id = static_cast<UINT_PTR>(0x51a7f0139c2b8411ull);
    static constexpr UINT k_timer_interval_ms = 50u;

    void Reset();

    void SetBytesTotal(uint64_t total) { _bytes_total.store(total, std::memory_order_relaxed); }

    void SetBytesRead(uint64_t read) { _bytes_read.store(read, std::memory_order_relaxed); }

    void AddBytesRead(uint64_t delta) { _bytes_read.fetch_add(delta, std::memory_order_relaxed); }

    [[nodiscard]] uint64_t BytesTotal() const { return _bytes_total.load(std::memory_order_relaxed); }

    [[nodiscard]] uint64_t BytesRead() const { return _bytes_read.load(std::memory_order_relaxed); }

    // Returns [0, 100], or -1 when total == 0 (avoids division by zero).
    [[nodiscard]] int CalcPercent() const;

    void PushResult(LazyResult result);
    size_t PopBatch(std::vector<LazyResult>& out, size_t max_count = 64);
    [[nodiscard]] bool HasPendingResults();

    void StartTimer(HWND hwnd);
    void StopTimer(HWND hwnd);
    [[nodiscard]] bool IsTimerRunning() const { return _timer_running; }

    size_t BeginTask() { return _active_tasks.fetch_add(1, std::memory_order_relaxed); }

    void EndTask() { _active_tasks.fetch_sub(1, std::memory_order_relaxed); }

    [[nodiscard]] size_t ActiveTasks() const { return _active_tasks.load(std::memory_order_relaxed); }

    void SetCancelled(bool value) { _cancelled.store(value, std::memory_order_relaxed); }

    [[nodiscard]] bool IsCancelled() const { return _cancelled.load(std::memory_order_relaxed); }

    [[nodiscard]] std::wstring FormatProgressStatus(std::wstring_view base_label) const;
    [[nodiscard]] std::wstring FormatComputingCell() const;

    static constexpr std::wstring_view UncomputedText() { return L"(\u70B9\u51FB\u8BA1\u7B97)"; }
  };

  // Creates a 3-state checkbox image list (index 1=empty, 2=checked, 3=indeterminate/filled)
  // and attaches it to the given ListView as LVSIL_STATE. Returns the created HIMAGELIST (caller destroys).
  HIMAGELIST AttachTriStateImageList(HWND list);

  // Maps AlgoState <-> ListView 1-based state image index.
  void SetItemTriState(HWND list, int index, AlgoState state);
  AlgoState GetItemTriState(HWND list, int index);
} // namespace lazy
