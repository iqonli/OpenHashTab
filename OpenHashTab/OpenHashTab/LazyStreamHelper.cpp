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
#include <WindowsSupport.h>

#include "LazyStreamHelper.h"

#include "Utilities.h"

#include <algorithm>
#include <format>

namespace lazy {
  namespace {
    HBITMAP CreateCheckboxBitmap(HDC ref_dc, int size, AlgoState state) {
      HDC mem_dc = CreateCompatibleDC(ref_dc);
      BITMAPINFO bi{};
      bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      bi.bmiHeader.biWidth = size;
      bi.bmiHeader.biHeight = size;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;

      void* bits = nullptr;
      HBITMAP bmp = CreateDIBSection(mem_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
      if (!bmp) {
        DeleteDC(mem_dc);
        return nullptr;
      }

      HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

      // Clear background.
      RECT full{0, 0, size, size};
      FillRect(mem_dc, &full, GetSysColorBrush(COLOR_WINDOW));

      // Draw centered checkbox box.
      const int pad = std::max(1, size / 8);
      RECT box{pad, pad, size - pad, size - pad};

      if (state == AlgoState::Hidden) {
        DrawFrameControl(mem_dc, &box, DFC_BUTTON, DFCS_BUTTONCHECK);
      } else if (state == AlgoState::Auto) {
        DrawFrameControl(mem_dc, &box, DFC_BUTTON, DFCS_BUTTONCHECK | DFCS_CHECKED);
      } else {
        // Lazy (2): checkbox border + solid filled inner square (indeterminate style).
        DrawFrameControl(mem_dc, &box, DFC_BUTTON, DFCS_BUTTONCHECK);
        const int inner_pad = std::max(2, (box.right - box.left) / 4);
        RECT inner{
          box.left + inner_pad,
          box.top + inner_pad,
          box.right - inner_pad,
          box.bottom - inner_pad,
        };
        HBRUSH fill = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        FillRect(mem_dc, &inner, fill);
        DeleteObject(fill);
      }

      SelectObject(mem_dc, old_bmp);
      DeleteDC(mem_dc);
      return bmp;
    }
  } // namespace

  void LazyStreamState::Reset() {
    {
      std::lock_guard lock{_mutex};
      _queue.clear();
    }
    _bytes_read.store(0, std::memory_order_relaxed);
    _bytes_total.store(0, std::memory_order_relaxed);
  }

  int LazyStreamState::CalcPercent() const {
    const uint64_t total = _bytes_total.load(std::memory_order_relaxed);
    if (total == 0)
      return -1;
    const uint64_t read = std::min(_bytes_read.load(std::memory_order_relaxed), total);
    return static_cast<int>((read * 100u) / total);
  }

  void LazyStreamState::PushResult(LazyResult result) {
    std::lock_guard lock{_mutex};
    _queue.push_back(std::move(result));
  }

  size_t LazyStreamState::PopBatch(std::vector<LazyResult>& out, size_t max_count) {
    out.clear();
    std::lock_guard lock{_mutex};
    const size_t n = std::min(max_count, _queue.size());
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      out.push_back(std::move(_queue.front()));
      _queue.pop_front();
    }
    return n;
  }

  bool LazyStreamState::HasPendingResults() {
    std::lock_guard lock{_mutex};
    return !_queue.empty();
  }

  void LazyStreamState::StartTimer(HWND hwnd) {
    if (!_timer_running && hwnd) {
      SetTimer(hwnd, k_timer_id, k_timer_interval_ms, nullptr);
      _timer_running = true;
    }
  }

  void LazyStreamState::StopTimer(HWND hwnd) {
    if (_timer_running) {
      if (hwnd)
        KillTimer(hwnd, k_timer_id);
      _timer_running = false;
    }
  }

  std::wstring LazyStreamState::FormatProgressStatus(std::wstring_view base_label) const {
    const int pct = CalcPercent();
    if (pct < 0)
      return std::wstring{base_label};
    return std::format(L"{} {}%", base_label, pct);
  }

  std::wstring LazyStreamState::FormatComputingCell() const {
    const int pct = CalcPercent();
    if (pct < 0)
      return L"\u8BA1\u7B97\u4E2D...";
    return std::format(L"\u8BA1\u7B97\u4E2D... {}%", pct);
  }

  HIMAGELIST AttachTriStateImageList(HWND list) {
    const int size = std::max(16, utl::GetDpiScaledPixels(list, 16));
    HIMAGELIST images = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, 4, 1);
    if (!images)
      return nullptr;

    HDC dc = GetDC(list);
    // Index 0 is unused in ListView state image lists (1-based).
    const AlgoState states[] = {
      AlgoState::Hidden, // dummy 0
      AlgoState::Hidden, // 1 = unchecked (0)
      AlgoState::Auto,   // 2 = checked (1)
      AlgoState::Lazy,   // 3 = indeterminate/filled (2)
    };
    for (const AlgoState state : states) {
      HBITMAP bmp = CreateCheckboxBitmap(dc, size, state);
      if (bmp) {
        ImageList_AddMasked(images, bmp, CLR_NONE);
        DeleteObject(bmp);
      }
    }
    ReleaseDC(list, dc);

    ListView_SetImageList(list, images, LVSIL_STATE);
    return images;
  }

  void SetItemTriState(HWND list, int index, AlgoState state) {
    const UINT img_index = static_cast<UINT>(state) + 1u; // 1=Hidden, 2=Auto, 3=Lazy
    LVITEMW item{};
    item.stateMask = LVIS_STATEIMAGEMASK;
    item.state = INDEXTOSTATEIMAGEMASK(img_index);
    SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&item));
  }

  AlgoState GetItemTriState(HWND list, int index) {
    const UINT state = static_cast<UINT>(SendMessageW(list, LVM_GETITEMSTATE, static_cast<WPARAM>(index), LVIS_STATEIMAGEMASK));
    const UINT img_index = (state >> 12) & 0xFu;
    if (img_index == 2u)
      return AlgoState::Auto;
    if (img_index == 3u)
      return AlgoState::Lazy;
    return AlgoState::Hidden;
  }
} // namespace lazy
