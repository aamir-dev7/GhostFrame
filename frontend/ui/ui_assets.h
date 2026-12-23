#pragma once

#include <windows.h>

#include <string>

#include "frontend/ui/ui_icons_data.h"

namespace ce::ui {
namespace detail {

inline void ReplaceToken(std::string& doc, const char* token, const char* replacement) {
    const std::string needle(token);
    size_t pos = 0;
    while ((pos = doc.find(needle, pos)) != std::string::npos) {
        doc.replace(pos, needle.size(), replacement);
        pos += std::char_traits<char>::length(replacement);
    }
}

inline std::wstring Utf8ToWideHtml(std::string doc) {
    ReplaceToken(doc, "{{LOGO}}", kAsset_GHOSTFRAME_LOGO);
    ReplaceToken(doc, "{{REC}}", kAsset_ICON_RECORD);
    ReplaceToken(doc, "{{REPLAY}}", kAsset_ICON_REPLAY);
    ReplaceToken(doc, "{{SHOT}}", kAsset_ICON_SCREENSHOT);
    ReplaceToken(doc, "{{CAM}}", kAsset_ICON_CAMCORDER);
    ReplaceToken(doc, "{{QUAL}}", kAsset_ICON_QUALITY);
    ReplaceToken(doc, "{{FPS}}", kAsset_ICON_FPS);
    ReplaceToken(doc, "{{MON}}", kAsset_ICON_MONITOR);
    ReplaceToken(doc, "{{WAVE}}", kAsset_ICON_AUDIOWAVE);
    ReplaceToken(doc, "{{AUDIO}}", kAsset_ICON_AUDIO);
    ReplaceToken(doc, "{{MIC}}", kAsset_ICON_MIC);
    ReplaceToken(doc, "{{BITRATE}}", kAsset_ICON_BITRATE);
    ReplaceToken(doc, "{{FOLDER}}", kAsset_ICON_FOLDER);
    ReplaceToken(doc, "{{SETTINGS}}", kAsset_ICON_SETTINGS);
    ReplaceToken(doc, "{{PAUSE}}", kAsset_ICON_PAUSE);
    ReplaceToken(doc, "{{PLAY}}", kAsset_ICON_PLAY);

    const int n = MultiByteToWideChar(CP_UTF8, 0, doc.data(), static_cast<int>(doc.size()), nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, doc.data(), static_cast<int>(doc.size()), wide.data(), n);
    return wide;
}

}

inline std::wstring GetSideOverlayHtml() {
    std::string html = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>GhostFrame</title>
<style>
  :root {
    color-scheme: dark;
    --bg: #08090d;
    --surface: rgba(20, 23, 32, 0.88);
    --surface-solid: #141720;
    --surface-hi: rgba(30, 34, 46, 0.96);
    --line: rgba(255, 255, 255, 0.065);
    --line-hi: rgba(255, 255, 255, 0.13);
    --accent: #ff2638;
    --accent-hi: #ff4757;
    --accent-soft: rgba(255, 38, 56, 0.14);
    --accent-line: rgba(255, 38, 56, 0.52);
    --text: #f3f5fa;
    --text-2: #b9c0d0;
    --muted: #7b8296;
    --amber: #f59e0b;
    --green: #22c55e;
    --r-lg: 13px;
    --r-md: 10px;
    --r-sm: 7px;
    --ease: cubic-bezier(0.22, 1, 0.36, 1);
    --spring: cubic-bezier(0.34, 1.45, 0.64, 1);
  }

  * { box-sizing: border-box; -webkit-user-select: none; user-select: none; }
  html, body {
    margin: 0; padding: 0; width: 100%; height: 100%;
    background: #08090d !important; overflow: hidden;
    font-family: "Segoe UI Variable Text", "Segoe UI", system-ui, sans-serif;
    color: var(--text); -webkit-font-smoothing: antialiased;
  }
  button { font: inherit; color: inherit; margin: 0; }
  :focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
  :focus:not(:focus-visible) { outline: none; }

  .drawer {
    position: relative; width: 100%; height: 100%;
    display: flex; flex-direction: column; gap: 12px;
    padding: 16px 14px 14px;
    background:
      radial-gradient(320px 210px at 14% -4%, rgba(255, 38, 56, 0.11), transparent 72%),
      radial-gradient(240px 200px at 96% 100%, rgba(255, 255, 255, 0.03), transparent 70%),
      linear-gradient(180deg, #0f1219 0%, #090a0f 55%, #07080b 100%);
    box-shadow:
      inset 0 1px 0 rgba(255, 255, 255, 0.08),
      inset -1px 0 0 rgba(255, 255, 255, 0.04);
    border-right: 1px solid rgba(255, 255, 255, 0.1);
    transform: translate3d(0, 0, 0);
    opacity: 1;
    will-change: transform, opacity;
    transition: transform 240ms var(--ease), opacity 190ms ease;
  }
  .drawer.anim-closed {
    transform: translate3d(-32px, 0, 0) scale(0.985);
    opacity: 0;
    pointer-events: none;
  }

  /* Header */
  .head {
    position: relative;
    display: flex; align-items: center; justify-content: space-between;
    padding-bottom: 12px; flex-shrink: 0;
  }
  .head::after {
    content: ""; position: absolute; left: 0; right: 0; bottom: 0; height: 1px;
    background: linear-gradient(90deg, rgba(255, 38, 56, 0.42), rgba(255, 255, 255, 0.09) 48%, rgba(255, 255, 255, 0.02));
  }
  .brand { display: flex; align-items: center; gap: 10px; }
  .brand img {
    width: 28px; height: 28px; object-fit: contain;
    filter: drop-shadow(0 2px 6px rgba(0, 0, 0, 0.55));
    transition: transform 220ms var(--spring);
  }
  .brand:hover img { transform: scale(1.06); }
  .brand-title { font-size: 16px; font-weight: 700; letter-spacing: -0.15px; }
  .brand-title span { color: var(--accent-hi); }
  .head-right { display: flex; align-items: center; gap: 7px; }
  .hk-pill {
    padding: 4px 8px; border-radius: var(--r-sm);
    font-size: 10px; font-weight: 700; letter-spacing: 0.6px; color: var(--text-2);
    background: linear-gradient(180deg, #181c27 0%, #10131b 100%);
    border: 1px solid rgba(255, 255, 255, 0.11);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.07), 0 2px 0 #050609;
    font-variant-numeric: tabular-nums;
  }
  .update-pill {
    display: none; align-items: center; gap: 5px;
    padding: 4px 8px; border-radius: var(--r-sm);
    font-size: 10px; font-weight: 700; letter-spacing: 0.4px; color: #bbf7d0;
    background: linear-gradient(180deg, rgba(34, 197, 94, 0.22), rgba(34, 197, 94, 0.12));
    border: 1px solid rgba(34, 197, 94, 0.45);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.07), 0 2px 0 #050609;
    font-variant-numeric: tabular-nums; cursor: pointer; white-space: nowrap;
    animation: pulse 1.6s ease-in-out infinite;
  }
  .update-pill.show { display: inline-flex; }
  .update-pill:hover { background: linear-gradient(180deg, rgba(34, 197, 94, 0.34), rgba(34, 197, 94, 0.18)); }
  .icon-btn {
    width: 30px; height: 30px; border-radius: var(--r-sm);
    display: inline-flex; align-items: center; justify-content: center; cursor: pointer;
    background: linear-gradient(180deg, rgba(28, 32, 44, 0.9), rgba(18, 20, 28, 0.95));
    border: 1px solid var(--line-hi);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.07), 0 2px 8px rgba(0, 0, 0, 0.35);
    transition: background 180ms var(--ease), border-color 180ms var(--ease), transform 140ms var(--spring), box-shadow 180ms var(--ease);
  }
  .icon-btn:hover {
    background: linear-gradient(180deg, rgba(38, 43, 58, 0.95), rgba(24, 27, 38, 0.98));
    border-color: rgba(255, 255, 255, 0.22);
    transform: translateY(-1px);
  }
  .icon-btn:active { transform: scale(0.92); }
  .icon-btn.on {
    border-color: var(--accent-line);
    background: linear-gradient(180deg, rgba(255, 38, 56, 0.22), rgba(143, 34, 45, 0.14));
    box-shadow: inset 0 1px 0 rgba(255, 160, 170, 0.2), 0 0 14px rgba(255, 38, 56, 0.22);
  }
  .icon-btn img { width: 15px; height: 15px; object-fit: contain; transition: transform 240ms var(--ease); }
  .icon-btn:hover img { transform: rotate(22deg); }

  /* Two views: capture and settings */
  .view-wrap { position: relative; flex: 1; min-height: 0; overflow: hidden; }
  .view {
    position: absolute; inset: 0;
    display: flex; flex-direction: column; gap: 13px;
    overflow-y: auto; padding: 3px 4px 4px 2px;
    transition: transform 250ms var(--ease), opacity 200ms ease;
  }
  .view::-webkit-scrollbar { width: 4px; }
  .view::-webkit-scrollbar-thumb { background: rgba(255, 255, 255, 0.12); border-radius: 4px; }
  .view::-webkit-scrollbar-thumb:hover { background: rgba(255, 255, 255, 0.22); }
  .view.hidden-left { transform: translateX(-18px) scale(0.985); opacity: 0; pointer-events: none; }
  .view.hidden-right { transform: translateX(18px) scale(0.985); opacity: 0; pointer-events: none; }

  /* Action tiles */
  .tiles { display: grid; grid-template-columns: repeat(4, 1fr); gap: 7px; flex-shrink: 0; }
  .tile {
    position: relative; overflow: hidden;
    display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 6px;
    min-height: 76px; padding: 10px 4px 9px;
    background: linear-gradient(165deg, rgba(27, 31, 43, 0.92) 0%, rgba(16, 18, 26, 0.96) 100%);
    border: 1px solid rgba(255, 255, 255, 0.09);
    border-radius: var(--r-lg);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.07), 0 4px 12px rgba(0, 0, 0, 0.32);
    color: var(--text-2); cursor: pointer;
    transition:
      background 190ms var(--ease),
      border-color 190ms var(--ease),
      color 190ms var(--ease),
      box-shadow 200ms var(--ease),
      transform 160ms var(--spring);
  }
  .tile::before {
    content: ""; position: absolute; inset: 0; pointer-events: none;
    background: linear-gradient(125deg, rgba(255, 255, 255, 0.14) 0%, rgba(255, 255, 255, 0) 48%);
    opacity: 0; transform: translateX(-35%);
    transition: opacity 220ms ease, transform 340ms var(--ease);
  }
  .tile img {
    width: 20px; height: 20px; object-fit: contain;
    filter: drop-shadow(0 2px 4px rgba(0, 0, 0, 0.45));
    transition: transform 200ms var(--spring);
  }
  .tile-lbl { font-size: 11px; font-weight: 600; line-height: 1.2; text-align: center; font-variant-numeric: tabular-nums; }
  .tile:hover {
    background: linear-gradient(165deg, rgba(36, 41, 56, 0.96) 0%, rgba(21, 24, 34, 0.98) 100%);
    border-color: rgba(255, 255, 255, 0.2);
    color: var(--text);
    transform: translateY(-2px);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.12), 0 8px 18px rgba(0, 0, 0, 0.45);
  }
  .tile:hover::before { opacity: 1; transform: translateX(18%); }
  .tile:hover img { transform: scale(1.08); }
  .tile:active { transform: translateY(0) scale(0.95); }
  .tile.active {
    background: linear-gradient(165deg, rgba(64, 22, 30, 0.92) 0%, rgba(30, 14, 19, 0.96) 100%);
    border-color: rgba(255, 56, 74, 0.45);
    color: #fff;
    box-shadow: inset 0 1px 0 rgba(255, 160, 170, 0.18), 0 4px 16px rgba(255, 38, 56, 0.16);
  }
  .tile.rec-live {
    background: linear-gradient(165deg, #ff3447 0%, #c81428 100%);
    border-color: rgba(255, 140, 152, 0.6);
    color: #fff;
    animation: recBreath 2.1s ease-in-out infinite;
  }
  @keyframes recBreath {
    0%, 100% { box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.28), 0 4px 18px rgba(255, 38, 56, 0.36); }
    50% { box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.36), 0 6px 26px rgba(255, 38, 56, 0.62); }
  }
  .tile.paused {
    background: linear-gradient(165deg, rgba(245, 158, 11, 0.24) 0%, rgba(120, 75, 8, 0.22) 100%);
    border-color: rgba(245, 158, 11, 0.62);
    color: #fde68a;
    box-shadow: inset 0 1px 0 rgba(254, 243, 199, 0.18), 0 4px 16px rgba(245, 158, 11, 0.18);
  }
  .tile.disabled { opacity: 0.36; pointer-events: none; filter: grayscale(0.35); }
  .hold-bar {
    position: absolute; left: 0; bottom: 0; height: 2.5px; width: 0%;
    background: linear-gradient(90deg, var(--accent), #ff7a85);
    box-shadow: 0 0 8px rgba(255, 38, 56, 0.75);
    transition: width 60ms linear;
  }
  .hold-hint { font-size: 9px; color: var(--muted); font-weight: 600; margin-top: -3px; letter-spacing: 0.15px; }

  /* Desktop / Game Mode Switcher */
  .mode-seg {
    display: grid; grid-template-columns: 1fr 1fr; gap: 4px; flex-shrink: 0;
    padding: 3.5px; border-radius: var(--r-md);
    background: #07080c;
    border: 1px solid rgba(255, 255, 255, 0.08);
    box-shadow: inset 0 2px 6px rgba(0, 0, 0, 0.65);
  }
  .mode-btn {
    display: flex; align-items: center; justify-content: center; gap: 7px;
    padding: 7.5px 10px; border: 1px solid transparent; border-radius: 7.5px; cursor: pointer;
    background: transparent; color: var(--muted); font-size: 11.5px; font-weight: 700; letter-spacing: 0.15px;
    transition: background 180ms var(--ease), border-color 180ms var(--ease), color 180ms var(--ease), box-shadow 180ms var(--ease), transform 140ms var(--spring);
  }
  .mode-btn img { width: 14px; height: 14px; object-fit: contain; opacity: 0.6; transition: opacity 180ms ease, transform 180ms var(--spring); }
  .mode-btn:hover { color: var(--text-2); background: rgba(255, 255, 255, 0.04); }
  .mode-btn:active { transform: scale(0.97); }
  .mode-btn.on {
    background: linear-gradient(180deg, rgba(64, 22, 30, 0.96) 0%, rgba(36, 15, 21, 0.98) 100%);
    border-color: rgba(255, 56, 74, 0.5); color: #fff;
    box-shadow: inset 0 1px 0 rgba(255, 160, 170, 0.22), 0 3px 12px rgba(255, 38, 56, 0.22);
  }
  .mode-btn.on img { opacity: 1; transform: scale(1.06); }

  /* Section labels */
  .sec-hd { display: flex; align-items: center; gap: 8px; margin-top: 2px; flex-shrink: 0; }
  .sec-hd img { width: 13.5px; height: 13.5px; object-fit: contain; opacity: 0.8; }
  .sec-hd span {
    font-size: 10px; font-weight: 800; letter-spacing: 1px; text-transform: uppercase;
    color: var(--muted); white-space: nowrap;
  }
  .sec-hd::after {
    content: ""; flex: 1; height: 1px;
    background: linear-gradient(90deg, rgba(255, 255, 255, 0.1), rgba(255, 255, 255, 0.02));
  }

  /* Setting rows */
  .rows { display: flex; flex-direction: column; gap: 6px; }
  .s-row {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    min-height: 44px; padding: 6px 8px 6px 12px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.88) 0%, rgba(17, 19, 27, 0.94) 100%);
    border: 1px solid var(--line);
    border-radius: var(--r-md);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.04);
    transition: border-color 180ms var(--ease), background 180ms var(--ease);
  }
  .s-row:hover { border-color: rgba(255, 255, 255, 0.13); background: linear-gradient(180deg, rgba(29, 33, 45, 0.92) 0%, rgba(20, 23, 32, 0.96) 100%); }
  .s-left { display: flex; align-items: center; gap: 9px; font-size: 12px; font-weight: 600; color: var(--text-2); }
  .s-left img { width: 15px; height: 15px; object-fit: contain; opacity: 0.88; }

  /* Dropdowns */
  .c-dd { position: relative; }
  .c-btn {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    min-width: 150px; padding: 6px 10px; cursor: pointer;
    background: linear-gradient(180deg, #0d1017 0%, #090b10 100%);
    border: 1px solid rgba(255, 255, 255, 0.11); border-radius: var(--r-sm);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.05);
    font-size: 12px; font-weight: 600; color: var(--text);
    transition: border-color 160ms var(--ease), background 160ms var(--ease), box-shadow 160ms var(--ease);
  }
  .c-btn:hover, .c-dd.open .c-btn {
    border-color: var(--accent-line);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.07), 0 0 0 2px rgba(255, 38, 56, 0.12);
  }
  .c-btn .caret { font-size: 9px; color: var(--muted); transition: transform 180ms var(--ease); }
  .c-dd.open .c-btn .caret { transform: rotate(180deg); color: var(--accent-hi); }
  .c-menu {
    position: absolute; right: 0; top: calc(100% + 6px); z-index: 90;
    display: none; flex-direction: column; gap: 2px; min-width: 184px; padding: 5px;
    background: rgba(17, 20, 29, 0.97);
    -webkit-backdrop-filter: blur(18px); backdrop-filter: blur(18px);
    border: 1px solid rgba(255, 255, 255, 0.14); border-radius: var(--r-md);
    box-shadow: 0 16px 36px rgba(0, 0, 0, 0.72), inset 0 1px 0 rgba(255, 255, 255, 0.08);
    transform-origin: top right;
  }
  .c-dd.open .c-menu { display: flex; animation: menuIn 150ms var(--spring); }
  @keyframes menuIn {
    from { opacity: 0; transform: translateY(-6px) scale(0.96); }
    to { opacity: 1; transform: none; }
  }
  .c-opt {
    display: flex; align-items: center; justify-content: space-between;
    padding: 7.5px 9px; border: none; border-radius: var(--r-sm); cursor: pointer;
    background: transparent; color: var(--text-2); font-size: 12px; font-weight: 600; text-align: left;
    transition: background 140ms var(--ease), color 140ms var(--ease), padding-left 140ms var(--ease);
  }
  .c-opt:hover { background: rgba(255, 255, 255, 0.07); color: var(--text); padding-left: 11px; }
  .c-opt.sel { color: #fff; background: rgba(255, 38, 56, 0.1); }
  .c-opt.sel::after {
    content: ""; width: 6px; height: 6px; border-radius: 50%;
    background: var(--accent-hi); box-shadow: 0 0 8px rgba(255, 38, 56, 0.75);
  }

  /* Bitrate */
  .br-wrap { display: flex; align-items: center; gap: 8px; }
  .chip-mini {
    padding: 4px 9px; cursor: pointer;
    background: rgba(255, 255, 255, 0.03); border: 1px solid var(--line-hi); border-radius: var(--r-sm);
    font-size: 10.5px; font-weight: 700; color: var(--muted);
    transition: background 160ms var(--ease), border-color 160ms var(--ease), color 160ms var(--ease), transform 120ms var(--spring);
  }
  .chip-mini:hover { color: var(--text); border-color: rgba(255, 255, 255, 0.24); }
  .chip-mini:active { transform: scale(0.93); }
  .chip-mini.on {
    background: var(--accent-soft); border-color: var(--accent-line); color: #ffb8bf;
    box-shadow: 0 0 10px rgba(255, 38, 56, 0.16);
  }
  .br-wrap input[type=range] {
    -webkit-appearance: none; appearance: none;
    width: 84px; height: 4px; border-radius: 999px;
    background: rgba(255, 255, 255, 0.14); outline: none; cursor: pointer;
  }
  .br-wrap input[type=range]::-webkit-slider-thumb {
    -webkit-appearance: none; appearance: none;
    width: 13px; height: 13px; border-radius: 50%;
    background: var(--accent-hi); border: 2px solid #fff;
    box-shadow: 0 0 8px rgba(255, 38, 56, 0.6);
    cursor: pointer; transition: transform 140ms var(--spring);
  }
  .br-wrap input[type=range]::-webkit-slider-thumb:hover { transform: scale(1.18); }
  .br-val {
    min-width: 70px; text-align: right;
    font-size: 11.5px; font-weight: 700; color: var(--text); font-variant-numeric: tabular-nums;
  }

  /* Audio cards */
  .audio-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 7px; }
  .a-card {
    display: flex; align-items: center; justify-content: space-between; gap: 6px;
    padding: 8.5px 9px 8.5px 10px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.88) 0%, rgba(17, 19, 27, 0.94) 100%);
    border: 1px solid var(--line); border-radius: var(--r-md);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.04);
    transition: border-color 180ms var(--ease);
  }
  .a-card:hover { border-color: rgba(255, 255, 255, 0.14); }
  .a-left { display: flex; align-items: center; gap: 7px; min-width: 0; font-size: 11.5px; font-weight: 600; color: var(--text-2); }
  .a-left img { width: 15px; height: 15px; object-fit: contain; opacity: 0.88; }
  .a-col { display: flex; flex-direction: column; gap: 4px; min-width: 0; }
  .a-vol { display: flex; align-items: center; gap: 7px; padding: 0 2px; }
  .a-vol span { font-size: 10px; font-weight: 700; color: var(--muted); white-space: nowrap; }
  .a-vol input[type=range] { flex: 1; min-width: 0; height: 3px; accent-color: var(--accent); cursor: pointer; }
  .a-vol-val { min-width: 32px; text-align: right; font-variant-numeric: tabular-nums; color: var(--text-2); }
  .pill-sw {
    display: inline-flex; align-items: center; gap: 6px;
    padding: 3px 4px 3px 8px; cursor: pointer;
    background: rgba(255, 255, 255, 0.05); border: 1px solid var(--line-hi); border-radius: 999px;
    font-size: 10px; font-weight: 800; letter-spacing: 0.4px; color: var(--muted);
    transition: background 180ms var(--ease), border-color 180ms var(--ease), color 180ms var(--ease), transform 120ms var(--spring);
  }
  .pill-sw:active { transform: scale(0.93); }
  .pill-sw .sw-dot { width: 8px; height: 8px; border-radius: 50%; background: #6b7280; transition: background 180ms ease, box-shadow 180ms ease; }
  .pill-sw.on { background: rgba(34, 197, 94, 0.16); border-color: rgba(34, 197, 94, 0.55); color: #86efac; }
  .pill-sw.on .sw-dot { background: var(--green); box-shadow: 0 0 8px rgba(34, 197, 94, 0.65); }

  /* Compact Game Capture Bar & Sub-view */
  .gc-bar {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 8.5px 10px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.9) 0%, rgba(17, 19, 27, 0.96) 100%);
    border: 1px solid var(--line-hi); border-radius: var(--r-md);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.05);
  }
  .gc-info { display: flex; flex-direction: column; gap: 2px; min-width: 0; flex: 1; }
  .gc-title-row { display: flex; align-items: center; gap: 7px; font-size: 12px; font-weight: 600; color: var(--text); }
  .gc-dot { width: 7px; height: 7px; border-radius: 50%; background: #6b7280; flex-shrink: 0; }
  .gc-dot.hooked { background: var(--green); box-shadow: 0 0 0 3px rgba(34, 197, 94, 0.2), 0 0 8px rgba(34, 197, 94, 0.5); }
  .gc-dot.detected { background: var(--amber); box-shadow: 0 0 0 3px rgba(245, 158, 11, 0.16); }
  .gc-sub { font-size: 10.5px; color: var(--muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .mini-btn {
    padding: 5px 10px; border-radius: var(--r-sm); cursor: pointer; flex-shrink: 0;
    background: linear-gradient(180deg, #161924 0%, #0d1017 100%);
    border: 1px solid var(--line-hi);
    font-size: 11px; font-weight: 600; color: var(--text-2);
    transition: border-color 150ms var(--ease), color 150ms var(--ease), background 150ms var(--ease), transform 120ms var(--spring);
  }
  .mini-btn:hover { border-color: var(--accent-line); color: var(--text); background: var(--surface-hi); transform: translateY(-1px); }
  .mini-btn:active { transform: scale(0.94); }
  .mini-btn.danger:hover { border-color: var(--accent); color: #ffb3ba; background: var(--accent-soft); }

  /* Games Sub-view */
  .sub-top { display: flex; align-items: center; justify-content: space-between; gap: 8px; flex-shrink: 0; }
  .sub-title { font-size: 13px; font-weight: 700; color: var(--text); }
  .add-row { display: flex; align-items: center; gap: 6px; }
  .txt-in {
    flex: 1; min-width: 0; padding: 6.5px 10px; border-radius: var(--r-sm);
    background: #0a0c11; border: 1px solid var(--line-hi);
    font: inherit; font-size: 11.5px; color: var(--text); outline: none;
    transition: border-color 150ms ease, box-shadow 150ms ease;
  }
  .txt-in:focus { border-color: var(--accent-line); box-shadow: 0 0 0 2px rgba(255, 38, 56, 0.14); }
  .item-list { display: flex; flex-direction: column; gap: 5px; }
  .item-row {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 7.5px 9.5px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.88) 0%, rgba(17, 19, 27, 0.94) 100%);
    border: 1px solid var(--line); border-radius: var(--r-md);
  }
  .item-main { display: flex; flex-direction: column; gap: 1px; min-width: 0; flex: 1; }
  .item-name { font-size: 11.5px; font-weight: 600; color: var(--text); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .item-meta { font-size: 10px; color: var(--muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .empty-note {
    padding: 11px; text-align: center; font-size: 11px; color: var(--muted);
    background: rgba(20, 23, 32, 0.55); border: 1px dashed var(--line-hi); border-radius: var(--r-md);
  }
  .target-preview { border: 1px solid var(--line); border-radius: var(--r-md); overflow: hidden; background: #000; }
  .target-preview img { width: 100%; height: 150px; object-fit: cover; display: none; }
  .target-preview-txt { padding: 10px 11px; font-size: 11px; color: var(--muted); line-height: 1.45; }
  .hint-note { font-size: 10.5px; color: var(--muted); line-height: 1.5; padding: 2px 2px 0; }
  .target-thumb { width: 74px; height: 42px; object-fit: cover; border-radius: 6px; border: 1px solid var(--line-hi); flex-shrink: 0; display: none; background: #000; }
  .item-row.is-selected { border-color: var(--accent-line); }
  /* Process list rows: real shell icon + plain exe name, like Task Manager. */
  .proc-row { align-items: center; gap: 8px; }
  .proc-icon { width: 16px; height: 16px; object-fit: contain; flex-shrink: 0; image-rendering: auto; }
  .proc-name { flex: 1; min-width: 0; font-size: 11.5px; font-weight: 600; color: var(--text); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .target-card-icon { width: 18px; height: 18px; object-fit: contain; flex-shrink: 0; }
  .select-proc-row {
    display: flex; align-items: center; gap: 8px; width: 100%; padding: 9px 11px; cursor: pointer;
    font: inherit; font-size: 12px; font-weight: 600; color: var(--text);
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.9) 0%, rgba(17, 19, 27, 0.96) 100%);
    border: 1px solid var(--line-hi); border-radius: var(--r-md);
  }
  .select-proc-cur { flex: 1; min-width: 0; text-align: right; font-weight: 500; font-size: 11px; color: var(--muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .select-proc-arrow { color: var(--muted); font-size: 10px; flex-shrink: 0; }
  .select-proc { position: relative; }
  /* Cheat-Engine-style popup: floats over the content below instead of
     pushing the layout down when it opens. */
  .process-expand {
    position: absolute; top: calc(100% + 6px); left: 0; right: 0; z-index: 60;
    display: flex; flex-direction: column; gap: 6px;
    max-height: 330px; overflow-y: auto;
    padding: 8px; background: #12141c;
    border: 1px solid var(--line-hi); border-radius: var(--r-md);
    box-shadow: 0 14px 34px rgba(0, 0, 0, 0.55);
  }
  .item-row.clickable { cursor: pointer; }
  .item-row.clickable:hover { border-color: var(--accent-line); }
  .target-card {
    display: flex; align-items: center; gap: 10px; padding: 8px 10px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.9) 0%, rgba(17, 19, 27, 0.96) 100%);
    border: 1px solid var(--accent-line); border-radius: var(--r-md);
  }
  .target-card-img { width: 112px; height: 63px; object-fit: cover; border-radius: 6px; border: 1px solid var(--line-hi); background: #000; flex-shrink: 0; display: none; }
  .target-card-info { display: flex; flex-direction: column; gap: 2px; min-width: 0; flex: 1; }
  .target-card-name { font-size: 12px; font-weight: 600; color: var(--text); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }


  /* Recent Recordings */
  .sec-hd-btn {
    margin-left: auto; padding: 2.5px 8px; border-radius: var(--r-sm); cursor: pointer;
    background: rgba(255, 255, 255, 0.03); border: 1px solid var(--line-hi); font-size: 10px; font-weight: 600; color: var(--muted);
    transition: border-color 140ms var(--ease), color 140ms var(--ease), background 140ms var(--ease);
  }
  .sec-hd-btn:hover { border-color: rgba(255, 255, 255, 0.25); color: var(--text); background: rgba(255, 255, 255, 0.06); }
  .rec-list { display: flex; flex-direction: column; gap: 5px; }
  .rec-row {
    display: flex; align-items: center; justify-content: space-between; gap: 6px;
    padding: 7px 8px 7px 10px;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.88) 0%, rgba(17, 19, 27, 0.94) 100%);
    border: 1px solid var(--line); border-radius: var(--r-md);
    transition: border-color 160ms var(--ease), background 160ms var(--ease);
  }
  .rec-row:hover { border-color: rgba(255, 255, 255, 0.14); background: linear-gradient(180deg, rgba(30, 34, 46, 0.92) 0%, rgba(20, 23, 32, 0.96) 100%); }
  .rec-acts { display: flex; align-items: center; gap: 4px; flex-shrink: 0; }
  .act-xs {
    padding: 4px 7.5px; border-radius: 6px; cursor: pointer;
    background: #0c0e14; border: 1px solid var(--line-hi);
    font-size: 10.5px; font-weight: 600; color: var(--text-2);
    transition: border-color 140ms var(--ease), color 140ms var(--ease), background 140ms var(--ease), transform 120ms var(--spring);
  }
  .act-xs:hover { border-color: var(--accent-line); color: var(--text); background: var(--surface-hi); transform: translateY(-1px); }
  .act-xs:active { transform: scale(0.93); }
  .act-xs.del:hover { border-color: var(--accent); color: #ffb3ba; background: var(--accent-soft); }

  /* Hotkey buttons */
  .hk-btn {
    min-width: 112px; padding: 5px 10px; cursor: pointer;
    background: linear-gradient(180deg, #161923 0%, #0c0e14 100%);
    border: 1px solid rgba(255, 255, 255, 0.13); border-radius: var(--r-sm);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.06), 0 2px 0 #050608;
    font-size: 11px; font-weight: 700; letter-spacing: 0.4px; color: var(--text); text-align: center;
    transition: border-color 150ms var(--ease), transform 120ms var(--spring), box-shadow 160ms var(--ease);
  }
  .hk-btn:hover { border-color: var(--accent-line); transform: translateY(-1px); }
  .hk-btn:active { transform: translateY(1px); box-shadow: none; }
  .hk-btn.listening {
    border-color: var(--accent-hi); background: var(--accent-soft); color: #ffd4d8;
    animation: recBreath 1.2s ease-in-out infinite;
  }

  .folder-btn {
    display: flex; align-items: center; justify-content: center; gap: 8px;
    width: 100%; padding: 10px; cursor: pointer;
    background: linear-gradient(180deg, rgba(24, 27, 37, 0.92) 0%, rgba(16, 18, 26, 0.96) 100%);
    border: 1px solid var(--line-hi); border-radius: var(--r-md);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.05);
    font-size: 12px; font-weight: 600; color: var(--text-2);
    transition: color 160ms var(--ease), border-color 160ms var(--ease), background 160ms var(--ease), transform 140ms var(--spring);
  }
  .folder-btn:hover {
    color: var(--text); border-color: var(--accent-line);
    background: linear-gradient(180deg, rgba(34, 38, 52, 0.96) 0%, rgba(20, 23, 32, 0.98) 100%);
    transform: translateY(-1px);
  }
  .folder-btn:active { transform: scale(0.98); }
  .folder-btn img { width: 15px; height: 15px; object-fit: contain; }

  /* Toast: floats above the footer, does not shift layout */
  .toast-bar {
    position: absolute; left: 14px; right: 14px; bottom: 66px; z-index: 50;
    display: flex; align-items: center; padding: 9px 12px;
    background: rgba(18, 21, 30, 0.96);
    -webkit-backdrop-filter: blur(16px); backdrop-filter: blur(16px);
    border: 1px solid var(--accent-line); border-radius: var(--r-md);
    font-size: 11.5px; font-weight: 600; color: var(--text);
    box-shadow: 0 14px 32px rgba(0, 0, 0, 0.65), inset 0 1px 0 rgba(255, 255, 255, 0.08);
    opacity: 0; transform: translateY(8px) scale(0.98); pointer-events: none;
    transition: opacity 200ms var(--ease), transform 200ms var(--spring);
  }
  .toast-bar.show { opacity: 1; transform: none; }

  /* Footer */
  .foot {
    position: relative;
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding-top: 12px; flex-shrink: 0;
  }
  .foot::before {
    content: ""; position: absolute; left: 0; right: 0; top: 0; height: 1px;
    background: linear-gradient(90deg, rgba(255, 255, 255, 0.09), rgba(255, 255, 255, 0.03));
  }
  .ready-pill {
    display: inline-flex; align-items: center; gap: 6.5px; flex-shrink: 0;
    padding: 4.5px 9.5px; border-radius: var(--r-sm);
    background: linear-gradient(180deg, rgba(24, 28, 38, 0.95), rgba(14, 16, 23, 0.98));
    border: 1px solid var(--line-hi);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.06);
    font-size: 10.5px; font-weight: 700; letter-spacing: 0.35px; color: var(--text-2);
    font-variant-numeric: tabular-nums; white-space: nowrap;
  }
  .ready-dot { width: 8px; height: 8px; border-radius: 50%; background: #6b7280; transition: background 200ms ease, box-shadow 200ms ease; }
  .ready-pill.on .ready-dot { background: var(--green); box-shadow: 0 0 0 3px rgba(34, 197, 94, 0.2), 0 0 8px rgba(34, 197, 94, 0.55); }
  .ready-pill.init .ready-dot { background: var(--amber); box-shadow: 0 0 0 3px rgba(245, 158, 11, 0.16); animation: pulse 1.2s ease-in-out infinite; }
  .ready-pill.err { border-color: rgba(255, 38, 56, 0.52); color: #ffb3ba; }
  .ready-pill.err .ready-dot { background: var(--accent); box-shadow: 0 0 0 3px rgba(255, 38, 56, 0.2); }
  .ready-pill.rec { border-color: var(--accent-line); color: #ffd6da; }
  .ready-pill.rec .ready-dot { background: var(--accent-hi); box-shadow: 0 0 0 3px rgba(255, 38, 56, 0.24), 0 0 10px rgba(255, 38, 56, 0.65); animation: pulse 1.2s ease-in-out infinite; }
  .ready-pill.paused { border-color: rgba(245, 158, 11, 0.55); color: #fde68a; }
  .ready-pill.paused .ready-dot { background: var(--amber); box-shadow: 0 0 0 3px rgba(245, 158, 11, 0.2); }
  .drift-badge {
    display: none; padding: 4.5px 8px; border-radius: var(--r-sm);
    font-size: 10px; font-weight: 700; font-variant-numeric: tabular-nums; white-space: nowrap;
    color: #fde68a; background: rgba(245, 158, 11, 0.12); border: 1px solid rgba(245, 158, 11, 0.45);
  }
  .drift-badge.show { display: inline-flex; }
  .drift-badge.bad { color: #ffb3ba; border-color: rgba(255, 38, 56, 0.52); background: rgba(255, 38, 56, 0.12); }
  .profile-editor {
    display: none; margin-top: 8px; padding: 10px;
    border: 1px solid var(--line-hi); border-radius: var(--r-md);
    background: linear-gradient(180deg, rgba(24, 28, 38, 0.95), rgba(14, 16, 23, 0.98));
  }
  .profile-editor.show { display: block; }
  .pe-head { display: flex; align-items: center; justify-content: space-between; margin-bottom: 6px; font-size: 11.5px; font-weight: 700; color: var(--text-2); }
  .pe-select {
    background: rgba(255, 255, 255, 0.05); color: var(--text); border: 1px solid var(--line-hi);
    border-radius: var(--r-sm); font-family: inherit; font-size: 10.5px; padding: 4px 6px;
  }
  .item-actions { display: flex; gap: 6px; flex-shrink: 0; }
  @keyframes pulse { 50% { opacity: 0.35; } }
  .foot-keys {
    min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap;
    font-size: 10.5px; font-weight: 600; color: var(--muted);
  }
  .foot-left { display: flex; align-items: center; gap: 8px; min-width: 0; }
  .check-update-btn {
    flex-shrink: 0; padding: 4.5px 9.5px; border-radius: var(--r-sm);
    background: linear-gradient(180deg, rgba(24, 28, 38, 0.95), rgba(14, 16, 23, 0.98));
    border: 1px solid var(--line-hi); color: var(--text-2); cursor: pointer;
    font-family: inherit; font-size: 10.5px; font-weight: 700; letter-spacing: 0.35px;
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.06); white-space: nowrap;
  }
  .check-update-btn:hover { border-color: var(--accent-line); color: var(--text); }
  .check-update-btn:disabled { opacity: 0.55; cursor: default; }

  @media (prefers-reduced-motion: reduce) {
    *, *::before, *::after { animation: none !important; transition: none !important; }
  }
</style>
</head>
<body>
<div class="drawer anim-closed" id="ovDrawer">
  <div class="head">
    <div class="brand">
      <img src="{{LOGO}}" alt="GF" />
      <div class="brand-title">Ghost<span>Frame</span></div>
    </div>
    <div class="head-right">
      <button class="update-pill" id="ovUpdatePill" title="Update downloaded - click to restart and install" onclick="send({cmd:'install_update'})">Update <span id="ovUpdateVer"></span></button>
      <div class="hk-pill" id="ovHotkeyPill">ALT + Z</div>
      <button class="icon-btn" id="btnSettingsToggle" onclick="toggleSettingsView()" title="Settings &amp; Shortcuts">
        <img src="{{SETTINGS}}" alt="Settings" />
      </button>
    </div>
  </div>

  <div class="view-wrap">
    <!-- CAPTURE VIEW -->
    <div class="view" id="viewCapture">
      <div class="tiles">
        <button class="tile active" id="ovTileRec" onclick="send({cmd:'toggle_record'})">
          <img src="{{REC}}" alt="" />
          <div class="tile-lbl" id="ovRecLbl">Record</div>
        </button>
        <button class="tile disabled" id="ovTilePause" onclick="send({cmd:'toggle_pause'})">
          <img src="{{PAUSE}}" id="ovPauseIcon" alt="" />
          <div class="tile-lbl" id="ovPauseLbl">Pause</div>
        </button>
        <button class="tile" id="ovTileReplay" onclick="send({cmd:'instant_replay_action'})">
          <img src="{{REPLAY}}" alt="" />
          <div class="tile-lbl" id="ovReplayLbl">Instant<br/>Replay</div>
        </button>
        <button class="tile" id="ovTileShot">
          <img src="{{SHOT}}" alt="" />
          <div class="tile-lbl">Screenshot</div>
          <div class="hold-hint">Hold 1s Region</div>
          <div class="hold-bar" id="shotHoldBar"></div>
        </button>
      </div>

      <div class="mode-seg" role="tablist" aria-label="Capture Mode">
        <button class="mode-btn on" id="btnModeDesktop" onclick="setCaptureMode('desktop')">
          <img src="{{MON}}" alt="" /><span>Desktop</span>
        </button>
        <button class="mode-btn" id="btnModeGame" onclick="setCaptureMode('game')">
          <img src="{{CAM}}" alt="" /><span>Game</span>
        </button>
      </div>

      <div class="select-proc">
        <button class="select-proc-row" id="selectProcRow" onclick="toggleProcessList()">
          <span>Select process</span>
          <span class="select-proc-cur" id="selectProcCurrent">Full desktop</span>
          <span class="select-proc-arrow" id="selectProcArrow">&#9662;</span>
        </button>
        <div class="process-expand" id="processExpand" style="display:none">
          <div class="item-list" id="processesListMain">
            <div class="empty-note">No windows found</div>
          </div>
          <div class="hint-note">Pick a process to record it.</div>
          <button class="sec-hd-btn" onclick="send({cmd:'refresh_games'})">Refresh</button>
        </div>
      </div>

      <div class="target-card" id="selectedTargetCard" style="display:none">
        <img class="target-card-icon" id="selectedTargetIcon" alt="" style="display:none" />
        <img class="target-card-img" id="selectedTargetImg" alt="" />
        <div class="target-card-info">
          <div class="target-card-name" id="selectedTargetName"></div>
        </div>
        <button class="mini-btn" onclick="toggleProcessList(true)">Change</button>
        <button class="mini-btn danger" title="Clear selection" onclick="clearTarget()">&times;</button>
      </div>

      <div class="gc-bar" id="activeGameBar" style="display:none">
        <div class="gc-info">
          <div class="gc-title-row"><span class="gc-dot" id="agDot"></span><span id="agText">Waiting for game...</span></div>
        </div>
        <button class="mini-btn" onclick="openGamesView()">Games</button>
      </div>

      <div class="sec-hd"><img src="{{CAM}}" /><span>Capture &amp; Quality</span><button class="sec-hd-btn" onclick="openQualityView()">Open</button></div>

      <div class="sec-hd"><img src="{{FOLDER}}" /><span>Recent Recordings</span><button class="sec-hd-btn" onclick="send({cmd:'refresh_recordings'})">Refresh</button></div>
      <div class="rec-list" id="recentList">
        <div class="empty-note">No recordings yet</div>
      </div>
    </div>

    <!-- CAPTURE & QUALITY SUB-VIEW -->
    <div class="view hidden-right" id="viewQuality">
      <div class="sub-top">
        <div class="sub-title">Capture &amp; Quality</div>
        <button class="mini-btn" onclick="closeQualityView()">&larr; Back</button>
      </div>
      <div class="rows">
        <div class="s-row">
          <div class="s-left"><img src="{{QUAL}}" /><span>Quality</span></div>
          <div class="c-dd" id="ddQuality">
            <button class="c-btn" onclick="toggleDd('ddQuality')"><span id="lblQuality">Original (Max)</span><span class="caret">&#9662;</span></button>
            <div class="c-menu">
              <button class="c-opt" data-val="original" onclick="pickQuality('original')">Original (Max)</button>
              <button class="c-opt" data-val="high" onclick="pickQuality('high')">High (Quality)</button>
              <button class="c-opt" data-val="balanced" onclick="pickQuality('balanced')">Balanced</button>
              <button class="c-opt" data-val="fast" onclick="pickQuality('fast')">Fast (Smooth)</button>
            </div>
          </div>
        </div>

        <div class="s-row">
          <div class="s-left"><img src="{{FPS}}" /><span>FPS</span></div>
          <div class="c-dd" id="ddFps">
            <button class="c-btn" onclick="toggleDd('ddFps')"><span id="lblFps">Original</span><span class="caret">&#9662;</span></button>
            <div class="c-menu">
              <button class="c-opt" data-val="original" onclick="pickFps('original')">Original</button>
              <button class="c-opt" data-val="30" onclick="pickFps('30')">30 FPS</button>
              <button class="c-opt" data-val="60" onclick="pickFps('60')">60 FPS</button>
              <button class="c-opt" data-val="120" onclick="pickFps('120')">120 FPS</button>
              <button class="c-opt" data-val="240" onclick="pickFps('240')">240 FPS</button>
            </div>
          </div>
        </div>

        <div class="s-row">
          <div class="s-left"><img src="{{BITRATE}}" /><span>Bitrate</span></div>
          <div class="br-wrap">
            <button class="chip-mini on" id="btnAutoBr" onclick="toggleAutoBr()">Auto</button>
            <input type="range" id="ovBrRange" min="10" max="250" step="1" value="75"
                   onpointerdown="this.dataset.busy='1'" onpointerup="this.dataset.busy='0'"
                   oninput="previewManualBr(this.value)" onchange="commitManualBr(this.value)" />
            <span class="br-val" id="ovBrVal">Smart Auto</span>
          </div>
        </div>

        <div class="s-row">
          <div class="s-left"><img src="{{MON}}" /><span>Resolution</span></div>
          <div class="c-dd" id="ddRes">
            <button class="c-btn" onclick="toggleDd('ddRes')"><span id="lblRes">Original</span><span class="caret">&#9662;</span></button>
            <div class="c-menu">
              <button class="c-opt" data-val="native" onclick="pickRes('native')">Original</button>
              <button class="c-opt" data-val="2160p" onclick="pickRes('2160p')">2160p (4K)</button>
              <button class="c-opt" data-val="1440p" onclick="pickRes('1440p')">1440p (2K)</button>
              <button class="c-opt" data-val="1080p" onclick="pickRes('1080p')">1080p (FHD)</button>
              <button class="c-opt" data-val="720p" onclick="pickRes('720p')">720p (HD)</button>
            </div>
          </div>
        </div>

        <div class="s-row">
          <div class="s-left"><img src="{{SETTINGS}}" /><span>Test my PC</span></div>
          <button class="mini-btn" onclick="send({cmd:'test_pc'})">Run test</button>
        </div>

        <div class="s-row">
          <div class="s-left"><img src="{{FPS}}" /><span>Low-end mode</span></div>
          <button class="mini-btn" onclick="send({cmd:'low_end_mode'})">Apply 720p30</button>
        </div>
      </div>
      <div class="hint-note">Beginners: the defaults already give max quality. These settings are for fine-tuning.</div>
    </div>

    <!-- GAMES SUB-VIEW -->
    <div class="view hidden-right" id="viewGames">
      <div class="sub-top">
        <div class="sub-title">Game Capture &amp; Games</div>
        <button class="mini-btn" onclick="closeGamesView()">&larr; Back</button>
      </div>

      <div class="sec-hd"><span>Detected Running Games</span><button class="sec-hd-btn" onclick="send({cmd:'refresh_games'})">Scan</button></div>
      <div class="item-list" id="detectedGamesList">
        <div class="empty-note">No games detected</div>
      </div>

      <div class="sec-hd"><span>Manual Custom Games (.exe)</span></div>
      <div class="add-row">
        <input class="txt-in" id="manualGameInput" type="text" placeholder="e.g. game.exe" onkeydown="if(event.key==='Enter')addManualGame()" />
        <button class="mini-btn" onclick="addManualGame()">Add</button>
        <button class="mini-btn" onclick="send({cmd:'browse_game_exe'})">Browse</button>
      </div>
      <div class="item-list" id="manualGamesList">
        <div class="empty-note">No manual games added</div>
      </div>

      <div class="sec-hd"><span>Application Profiles</span></div>
      <div class="item-list" id="profilesList">
        <div class="empty-note">No profiles configured</div>
      </div>
      <div class="profile-editor" id="profileEditor">
        <div class="pe-head"><span id="peTitle">Profile</span><button class="mini-btn" onclick="closeProfileEditor()">Close</button></div>
        <div class="s-row">
          <div class="s-left"><span>Video capture</span></div>
          <select class="pe-select" id="peCapture">
            <option value="inherit">Inherit</option>
            <option value="inject">Inject</option>
            <option value="wgc">WGC</option>
            <option value="dxgi_dup">DXGI Duplication</option>
            <option value="none">None</option>
          </select>
        </div>
        <div class="s-row">
          <div class="s-left"><span>DLL injection</span></div>
          <select class="pe-select" id="peInjection">
            <option value="auto">Auto</option>
            <option value="always">Always</option>
            <option value="never">Never</option>
          </select>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Monitor</span></div>
          <select class="pe-select" id="peMonitor">
            <option value="inherit">Inherit</option>
            <option value="auto">Auto</option>
            <option value="primary">Primary</option>
            <option value="window">Window</option>
            <option value="cursor">Cursor</option>
          </select>
        </div>
        <div class="s-row">
          <div class="s-left"><span>App audio</span></div>
          <select class="pe-select" id="peAudio">
            <option value="false">Off</option>
            <option value="true">On</option>
          </select>
        </div>
        <div class="s-row">
          <div class="s-left"><span>App volume</span></div>
          <input type="range" id="peVolume" min="0" max="200" step="5" value="100" />
        </div>
        <button class="mini-btn" onclick="saveProfile()">Save profile</button>
      </div>
    </div>

    <!-- SETTINGS & SHORTCUTS VIEW -->
    <div class="view hidden-right" id="viewSettings">
      <div class="sec-hd"><img src="{{WAVE}}" /><span>Audio (Lossless FLAC)</span></div>
      <div class="audio-grid">
        <div class="a-col">
          <div class="a-card">
            <div class="a-left"><img src="{{AUDIO}}" /><span>System Audio</span></div>
            <button class="pill-sw on" id="ovSys" onclick="toggleAudio('SystemAudio',this)"><span id="ovSysTxt">ON</span><span class="sw-dot"></span></button>
          </div>
          <div class="a-vol">
            <span>Vol</span>
            <input type="range" min="0" max="200" step="1" id="ovSysVol" onpointerdown="this.dataset.busy='1'" onpointerup="this.dataset.busy='0'" oninput="onAudioVolumeInput('SystemAudio',this.value)" onchange="commitAudioVolume('SystemAudio',this.value)" />
            <span class="a-vol-val" id="ovSysVolVal">100%</span>
          </div>
        </div>
        <div class="a-col">
          <div class="a-card">
            <div class="a-left"><img src="{{MIC}}" /><span>Microphone</span></div>
            <button class="pill-sw" id="ovMic" onclick="toggleAudio('Microphone',this)"><span id="ovMicTxt">OFF</span><span class="sw-dot"></span></button>
          </div>
          <div class="a-vol">
            <span>Vol</span>
            <input type="range" min="0" max="200" step="1" id="ovMicVol" onpointerdown="this.dataset.busy='1'" onpointerup="this.dataset.busy='0'" oninput="onAudioVolumeInput('Microphone',this.value)" onchange="commitAudioVolume('Microphone',this.value)" />
            <span class="a-vol-val" id="ovMicVolVal">100%</span>
          </div>
        </div>
      </div>

      <div class="sec-hd"><img src="{{SETTINGS}}" /><span>Shortcut Keys</span></div>
      <div class="rows">
        <div class="s-row">
          <div class="s-left"><span>Record Start / Stop</span></div>
          <button class="hk-btn" data-hk="start_stop" id="hkBtnRec" onclick="beginBind('start_stop',this)">F9</button>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Pause / Resume</span></div>
          <button class="hk-btn" data-hk="pause_resume" id="hkBtnPause" onclick="beginBind('pause_resume',this)">CTRL+P</button>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Toggle Overlay</span></div>
          <button class="hk-btn" data-hk="side_overlay" id="hkBtnOv" onclick="beginBind('side_overlay',this)">ALT+Z</button>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Save Instant Replay</span></div>
          <button class="hk-btn" data-hk="save_replay" id="hkBtnRep" onclick="beginBind('save_replay',this)">ALT+F10</button>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Full Screenshot</span></div>
          <button class="hk-btn" data-hk="screenshot" id="hkBtnShot" onclick="beginBind('screenshot',this)">CTRL+0</button>
        </div>
        <div class="s-row">
          <div class="s-left"><span>Region Screenshot</span></div>
          <button class="hk-btn" data-hk="region_screenshot" id="hkBtnReg" onclick="beginBind('region_screenshot',this)">CTRL+SHIFT+S</button>
        </div>
      </div>

      <div class="sec-hd"><img src="{{REPLAY}}" /><span>Instant Replay</span></div>
      <div class="rows">
        <div class="s-row">
          <div class="s-left"><span>Replay Buffer</span></div>
          <div class="c-dd" id="ddReplaySec">
            <button class="c-btn" onclick="toggleDd('ddReplaySec')"><span id="lblReplaySec">30 Seconds</span><span class="caret">&#9662;</span></button>
            <div class="c-menu">
              <button class="c-opt" data-val="15" onclick="pickReplaySec(15)">15 Seconds</button>
              <button class="c-opt" data-val="30" onclick="pickReplaySec(30)">30 Seconds</button>
              <button class="c-opt" data-val="60" onclick="pickReplaySec(60)">60 Seconds</button>
              <button class="c-opt" data-val="120" onclick="pickReplaySec(120)">120 Seconds</button>
            </div>
          </div>
        </div>
      </div>

      <button class="folder-btn" onclick="openGamesView()">
        <img src="{{CAM}}" alt="" />
        <span>Game Capture &amp; Custom Games</span>
      </button>

      <button class="folder-btn" onclick="send({cmd:'open_captures_folder'})">
        <img src="{{FOLDER}}" alt="" />
        <span>Open Captures &amp; Screenshots Folder</span>
      </button>
    </div>
  </div>

  <div class="toast-bar" id="ovToast"><span id="ovToastTxt"></span></div>

  <div class="foot">
    <div class="foot-left">
      <div class="ready-pill init" id="ovReadyPill" title="Initializing recorder..."><span id="ovStatusLbl">Status :</span><span class="ready-dot"></span><span id="ovStateTxt"></span></div>
      <span class="drift-badge" id="ovDrift"></span>
      <button class="check-update-btn" id="ovCheckUpdate" onclick="checkForUpdate()" title="Check for a GhostFrame update">Check update</button>
    </div>
    <div class="foot-keys" id="ovFootKeys">F9 Rec &middot; Ctrl+P Pause &middot; Ctrl+0 Shot</div>
  </div>
</div>

<script>
const send = (obj) => window.chrome?.webview?.postMessage(obj);
let settingsOpen = false;
let gamesOpen = false;
let qualityOpen = false;
let listeningBtn = null;
let toastTimer = null;
let shotHoldTimer = null;
let shotHoldTick = null;
let shotHoldTriggered = false;
let closeAnimTimer = null;
let lastState = {};

function setHotkeyCaptureLock(active) {
  send({ cmd: 'set_hotkey_capture', active: !!active });
}

function checkForUpdate() {
  const btn = document.getElementById('ovCheckUpdate');
  if (btn) { btn.disabled = true; btn.textContent = 'Checking...'; }
  send({ cmd: 'check_update' });
  setTimeout(() => { if (btn) { btn.disabled = false; btn.textContent = 'Check update'; } }, 5000);
}

function openProfileEditor(section) {
  const profiles = Array.isArray(lastState.profiles) ? lastState.profiles : [];
  const p = profiles.find((x) => x.section === section);
  if (!p) return;
  document.getElementById('peTitle').textContent = p.name || p.section;
  document.getElementById('peCapture').value = p.capture || 'inherit';
  document.getElementById('peInjection').value = p.injection || 'auto';
  document.getElementById('peMonitor').value = p.monitor || 'inherit';
  document.getElementById('peAudio').value = p.audioOn ? 'true' : 'false';
  document.getElementById('peVolume').value = (typeof p.audioVolume === 'number') ? p.audioVolume : 100;
  const editor = document.getElementById('profileEditor');
  editor.dataset.section = section;
  editor.classList.add('show');
}

function closeProfileEditor() {
  const editor = document.getElementById('profileEditor');
  if (!editor) return;
  editor.classList.remove('show');
  editor.dataset.section = '';
}

function saveProfile() {
  const editor = document.getElementById('profileEditor');
  const section = editor ? (editor.dataset.section || '') : '';
  if (!section) return;
  send({
    cmd: 'save_profile', section,
    capture: document.getElementById('peCapture').value,
    injection: document.getElementById('peInjection').value,
    monitor: document.getElementById('peMonitor').value,
    audio: document.getElementById('peAudio').value,
    volume: document.getElementById('peVolume').value,
  });
  closeProfileEditor();
}

function renderProfiles(profiles) {
  const list = document.getElementById('profilesList');
  if (!list) return;
  list.replaceChildren();
  if (profiles.length === 0) {
    const empty = document.createElement('div');
    empty.className = 'empty-note';
    empty.textContent = 'No profiles configured';
    list.appendChild(empty);
    return;
  }
  profiles.forEach((p) => {
    const row = document.createElement('div');
    row.className = 'item-row';
    const main = document.createElement('div');
    main.className = 'item-main';
    const name = document.createElement('div');
    name.className = 'item-name';
    name.textContent = p.name || p.section;
    const meta = document.createElement('div');
    meta.className = 'item-meta';
    meta.textContent = [p.process || p.windowTitle, p.capture, p.injection].filter(Boolean).join(' · ');
    main.appendChild(name);
    main.appendChild(meta);
    row.appendChild(main);
    const actions = document.createElement('div');
    actions.className = 'item-actions';
    const edit = document.createElement('button');
    edit.className = 'mini-btn';
    edit.textContent = 'Edit';
    edit.onclick = () => openProfileEditor(p.section);
    const remove = document.createElement('button');
    remove.className = 'mini-btn';
    remove.textContent = 'Delete';
    remove.onclick = () => {
      if (confirm('Remove profile ' + (p.name || p.section) + '?')) {
        send({ cmd: 'delete_profile', section: p.section });
      }
    };
    actions.appendChild(edit);
    actions.appendChild(remove);
    row.appendChild(actions);
    list.appendChild(row);
  });
}

function cancelListeningHotkey() {
  if (!listeningBtn) return;
  listeningBtn.classList.remove('listening');
  if (listeningBtn.dataset.prev !== undefined) listeningBtn.textContent = listeningBtn.dataset.prev;
  listeningBtn = null;
  setHotkeyCaptureLock(false);
}

function applyViewClasses() {
  document.getElementById('btnSettingsToggle').classList.toggle('on', settingsOpen);
  const anyOpen = settingsOpen || gamesOpen || qualityOpen;
  document.getElementById('viewCapture').className = 'view ' + (anyOpen ? 'hidden-left' : '');
  document.getElementById('viewSettings').className = 'view ' + (settingsOpen ? '' : 'hidden-right');
  document.getElementById('viewGames').className = 'view ' + (gamesOpen ? '' : 'hidden-right');
  document.getElementById('viewQuality').className = 'view ' + (qualityOpen ? '' : 'hidden-right');
}

function toggleSettingsView() {
  closeAllDd();
  if (settingsOpen) cancelListeningHotkey();
  settingsOpen = !settingsOpen;
  if (settingsOpen) { gamesOpen = false; qualityOpen = false; }
  applyViewClasses();
}

function openGamesView() {
  closeAllDd();
  cancelListeningHotkey();
  settingsOpen = false;
  gamesOpen = true;
  qualityOpen = false;
  applyViewClasses();
  send({ cmd: 'refresh_games' });
}

function openQualityView() {
  closeAllDd();
  cancelListeningHotkey();
  settingsOpen = false;
  gamesOpen = false;
  qualityOpen = true;
  applyViewClasses();
}

function closeQualityView() {
  closeAllDd();
  qualityOpen = false;
  applyViewClasses();
}

function closeGamesView() {
  closeAllDd();
  gamesOpen = false;
  applyViewClasses();
}

window.__gfSetOpen = function(open) {
  const drawer = document.getElementById('ovDrawer');
  if (!drawer) return;
  clearTimeout(closeAnimTimer);
  closeAnimTimer = null;
  if (open) {
    if (drawer.classList.contains('anim-closed')) {
      requestAnimationFrame(() => requestAnimationFrame(() => drawer.classList.remove('anim-closed')));
    }
  } else {
    closeAllDd();
    cancelListeningHotkey();
    drawer.classList.add('anim-closed');
    closeAnimTimer = setTimeout(() => {
      closeAnimTimer = null;
      send({ cmd: 'overlay_close_done' });
    }, 220);
  }
};

document.getElementById('ovDrawer')?.addEventListener('transitionend', (e) => {
  if (e.target.id === 'ovDrawer' && e.propertyName === 'transform' &&
      e.target.classList.contains('anim-closed')) {
    clearTimeout(closeAnimTimer);
    closeAnimTimer = null;
    send({ cmd: 'overlay_close_done' });
  }
});

function closeAllDd(exceptId) {
  document.querySelectorAll('.c-dd.open').forEach(el => {
    if (el.id !== exceptId) el.classList.remove('open');
  });
}
function toggleDd(id) {
  const el = document.getElementById(id);
  const wasOpen = el.classList.contains('open');
  closeAllDd(id);
  el.classList.toggle('open', !wasOpen);
}
window.addEventListener('click', (e) => {
  if (!e.target.closest('.c-dd')) closeAllDd();
});

function setDdValue(id, lblId, val, labelMap) {
  const dd = document.getElementById(id);
  if (!dd) return;
  dd.querySelectorAll('.c-opt').forEach(o => o.classList.toggle('sel', o.dataset.val === String(val)));
  const lbl = document.getElementById(lblId);
  if (lbl) lbl.textContent = labelMap[val] || val;
}

function pickQuality(preset) { closeAllDd(); send({ cmd: 'set_quality_preset', preset }); }
function pickFps(fps) { closeAllDd(); send({ cmd: 'set_video', fps }); }
function pickRes(resolution) { closeAllDd(); send({ cmd: 'set_resolution', resolution }); }
function pickReplaySec(sec) { closeAllDd(); send({ cmd: 'set_setting', section: 'Replay', key: 'duration_seconds', value: String(sec) }); }

function toggleAutoBr() {
  const btn = document.getElementById('btnAutoBr');
  const nextAuto = !btn.classList.contains('on');
  if (nextAuto) {
    send({ cmd: 'set_video', bitrate: 'auto', max_bitrate: 'auto' });
  } else {
    const v = parseInt(document.getElementById('ovBrRange').value || 75, 10);
    commitManualBr(v);
  }
}
function previewManualBr(v) {
  document.getElementById('btnAutoBr').classList.remove('on');
  document.getElementById('ovBrVal').textContent = v + ' Mbps';
}
function commitManualBr(v) {
  const m = Math.max(10, Math.min(250, parseInt(v, 10) || 75));
  send({ cmd: 'set_video', bitrate: m + 'Mbps', max_bitrate: Math.min(350, Math.round(m * 1.4)) + 'Mbps' });
}
function toggleAudio(sec, btn) {
  const next = !btn.classList.contains('on');
  send({ cmd: 'set_setting', section: sec, key: 'enabled', value: next ? 'true' : 'false' });
}
function onAudioVolumeInput(sec, value) {
  const label = document.getElementById(sec === 'SystemAudio' ? 'ovSysVolVal' : 'ovMicVolVal');
  if (label) label.textContent = value + '%';
}
function commitAudioVolume(sec, value) {
  const v = Math.max(0, Math.min(200, parseInt(value, 10) || 0));
  send({ cmd: 'set_setting', section: sec, key: 'volume', value: String(v) });
}

// 1-Second Hold on Screenshot -> Region Snip; quick click -> Full Screenshot
(function wireShotTile() {
  const tile = document.getElementById('ovTileShot');
  const bar = document.getElementById('shotHoldBar');
  let startMs = 0;
  const reset = () => {
    clearTimeout(shotHoldTimer);
    clearInterval(shotHoldTick);
    shotHoldTimer = null;
    shotHoldTick = null;
    bar.style.width = '0%';
  };
  tile.addEventListener('pointerdown', (e) => {
    if (e.button !== 0) return;
    reset();
    shotHoldTriggered = false;
    startMs = performance.now();
    shotHoldTick = setInterval(() => {
      const pct = Math.min(100, ((performance.now() - startMs) / 1000) * 100);
      bar.style.width = pct.toFixed(1) + '%';
    }, 33);
    shotHoldTimer = setTimeout(() => {
      shotHoldTriggered = true;
      reset();
      send({ cmd: 'screenshot_region' });
    }, 1000);
  });
  tile.addEventListener('pointerup', () => {
    const wasTriggered = shotHoldTriggered;
    reset();
    if (!wasTriggered) send({ cmd: 'screenshot' });
  });
  tile.addEventListener('pointerleave', reset);
  tile.addEventListener('pointercancel', reset);
})();

// Shortcut key capture
function beginBind(keyName, btn) {
  cancelListeningHotkey();
  listeningBtn = btn;
  btn.dataset.prev = btn.textContent;
  btn.classList.add('listening');
  btn.textContent = 'Press keys...';
  setHotkeyCaptureLock(true);
}

window.addEventListener('blur', () => {
  cancelListeningHotkey();
});

function keyNameFromEvent(e) {
  const k = e.key;
  if (!k || k === 'Control' || k === 'Shift' || k === 'Alt' || k === 'Meta') return null;
  if (/^F\d{1,2}$/i.test(k)) return k.toUpperCase();
  if (k === ' ') return 'SPACE';
  if (k === '-') return 'Minus';
  if (k === '=') return 'Plus';
  if (k.length === 1) return k.toUpperCase();
  const map = { Insert: 'INS', Delete: 'DEL', Home: 'HOME', End: 'END', PageUp: 'PGUP', PageDown: 'PGDN', ArrowUp: 'UP', ArrowDown: 'DOWN', ArrowLeft: 'LEFT', ArrowRight: 'RIGHT' };
  return map[k] || k.toUpperCase();
}

window.addEventListener('keydown', (e) => {
  if (listeningBtn) {
    e.preventDefault();
    e.stopPropagation();
    if (e.key === 'Escape') {
      cancelListeningHotkey();
      return;
    }
    const keyPart = keyNameFromEvent(e);
    if (!keyPart) return;
    const parts = [];
    if (e.ctrlKey) parts.push('CTRL');
    if (e.altKey) parts.push('ALT');
    if (e.shiftKey) parts.push('SHIFT');
    parts.push(keyPart);
    const combo = parts.join('+');
    const keyName = listeningBtn.dataset.hk;
    listeningBtn.classList.remove('listening');
    listeningBtn.textContent = combo;
    listeningBtn = null;
    setHotkeyCaptureLock(false);
    send({ cmd: 'set_hotkey', key: keyName, value: combo });
    return;
  }
  if (e.key === 'Escape') {
    // Escape peels back one layer at a time: dropdown, then subviews, then the overlay.
    if (document.querySelector('.c-dd.open')) { closeAllDd(); return; }
    if (gamesOpen) { closeGamesView(); return; }
    if (settingsOpen) { toggleSettingsView(); return; }
    send({ cmd: 'hide_overlay' });
  }
});

let processListOpen = false;
function toggleProcessList(force) {
  processListOpen = force === true ? true : (force === false ? false : !processListOpen);
  const ex = document.getElementById('processExpand');
  const arrow = document.getElementById('selectProcArrow');
  if (ex) ex.style.display = processListOpen ? '' : 'none';
  if (arrow) arrow.innerHTML = processListOpen ? '&#9652;' : '&#9662;';
  if (processListOpen) send({ cmd: 'refresh_games' });
}
function clearTarget() { send({ cmd: 'clear_target' }); }
document.addEventListener('click', (ev) => {
  if (!processListOpen) return;
  if (ev.target.closest && (ev.target.closest('.select-proc') || ev.target.closest('#selectedTargetCard'))) return;
  toggleProcessList(false);
});

function setCaptureMode(mode) {
  closeAllDd();
  send({ cmd: 'set_capture_mode', mode });
}

function addManualGame() {
  const inp = document.getElementById('manualGameInput');
  if (!inp) return;
  const val = inp.value.trim();
  if (!val) return;
  send({ cmd: 'add_manual_game', exe: val });
  inp.value = '';
}

function renderRecentClips(clips) {
  const list = document.getElementById('recentList');
  if (!list) return;
  list.replaceChildren();
  if (!Array.isArray(clips) || clips.length === 0) {
    const empty = document.createElement('div');
    empty.className = 'empty-note';
    empty.textContent = 'No recordings yet';
    list.appendChild(empty);
    return;
  }
  clips.forEach((c) => {
    const row = document.createElement('div');
    row.className = 'rec-row';
    const main = document.createElement('div');
    main.className = 'item-main';
    const name = document.createElement('div');
    name.className = 'item-name';
    name.title = c.name || '';
    name.textContent = c.name || '';
    const meta = document.createElement('div');
    meta.className = 'item-meta';
    meta.textContent = c.size || '';
    main.append(name, meta);

    const acts = document.createElement('div');
    acts.className = 'rec-acts';
    const mkBtn = (label, cls, cmd) => {
      const b = document.createElement('button');
      b.className = 'act-xs' + (cls ? ' ' + cls : '');
      b.textContent = label;
      b.onclick = () => send({ cmd, name: c.name });
      return b;
    };
    acts.append(
      mkBtn('Play', '', 'play_recording'),
      mkBtn('Folder', '', 'reveal_recording'),
      mkBtn('Del', 'del', 'delete_recording')
    );
    row.append(main, acts);
    list.appendChild(row);
  });
}

function renderGamesUi(s) {
  const detected = Array.isArray(s.detectedGames) ? s.detectedGames : [];
  const manual = Array.isArray(s.manualGames) ? s.manualGames : [];
  const isGameMode = (s.captureMode || 'desktop').toLowerCase() === 'game';

  const btnDesk = document.getElementById('btnModeDesktop');
  const btnGame = document.getElementById('btnModeGame');
  if (btnDesk) btnDesk.classList.toggle('on', !isGameMode);
  if (btnGame) btnGame.classList.toggle('on', isGameMode);

  const selected = detected.find((g) => g.selected) ||
    detected.find((g) => (s.targetPid && g.pid === s.targetPid) ||
      (s.targetExe && g.exe && g.exe.toLowerCase() === s.targetExe.toLowerCase())) ||
    (detected.length >= 1 ? detected[0] : null);

  const agBar = document.getElementById('activeGameBar');
  const agDot = document.getElementById('agDot');
  const agText = document.getElementById('agText');
  if (agBar && agDot && agText) {
    agBar.style.display = isGameMode ? 'flex' : 'none';
    if (isGameMode) {
      if (selected) {
        const gameLabel = (selected.title && selected.title !== selected.exe) ? selected.title : (selected.exe || 'Game');
        agDot.className = (selected.hooked || selected.activeCapture) ? 'gc-dot hooked' : 'gc-dot detected';
        agText.textContent = 'Playing: ' + gameLabel;
        agBar.title = [selected.exe, selected.api, selected.hooked ? 'GPU Hook' : 'Game Window'].filter(Boolean).join(' · ');
      } else {
        agDot.className = 'gc-dot';
        agText.textContent = s.targetExe ? ('Waiting: ' + s.targetExe) : 'Waiting for game...';
        agBar.title = 'Launch a game or click Games to manage targets';
      }
    }
  }

  // Unified process picker + target preview + target card (shared by both modes)
  const processes = Array.isArray(s.processes) ? s.processes : [];
  const procsList = document.getElementById('processesListMain');
  if (procsList) {
    procsList.replaceChildren();
    if (processes.length === 0) {
      const emptyProc = document.createElement('div');
      emptyProc.className = 'empty-note';
      emptyProc.textContent = 'No windows found - launch an app or game, then Scan';
      procsList.appendChild(emptyProc);
    } else {
      processes.forEach((p) => {
        const row = document.createElement('div');
        row.className = 'item-row proc-row' + (p.selected ? ' is-selected' : ' clickable');
        // Real task-manager icon, same shell image the Details tab shows.
        const icon = document.createElement('img');
        icon.className = 'proc-icon';
        icon.alt = '';
        icon.draggable = false;
        if (p.icon) icon.src = p.icon;
        const nm = document.createElement('div');
        nm.className = 'item-name proc-name';
        // Process name only, exactly like Task Manager: chatgpt.exe
        nm.textContent = p.exe || '';
        row.append(icon, nm);
        // Cheat-Engine style: clicking the process row itself selects it.
        const label = p.exe || 'this process';
        if (p.selected) {
          row.title = 'Recording target: ' + label;
        } else {
          row.title = 'Click to record only ' + label;
          row.onclick = () => { send({ cmd: 'select_process', exe: p.exe || '', pid: p.pid || 0 }); toggleProcessList(false); };
        }
        procsList.appendChild(row);
      });
    }
  }

  const previewUri = s.targetPreview || '';
  const setPreviewImg = (id) => {
    const el = document.getElementById(id);
    if (!el) return;
    if (previewUri) {
      if (el.getAttribute('data-uri') !== previewUri) { el.src = previewUri; el.setAttribute('data-uri', previewUri); }
      el.style.display = 'block';
    } else {
      el.style.display = 'none';
      el.removeAttribute('data-uri');
    }
  };
  setPreviewImg('selectedTargetImg');

  // Select-process row value + selected target card with mini preview. The
  // card only appears when a target is selected and pushes content below it
  // down; Change reopens the list, x clears the selection.
  const selLabel = s.targetExe || s.windowTargetExe || '';
  const selProc = processes.find((p) => p.selected) || null;
  const curEl = document.getElementById('selectProcCurrent');
  if (curEl) curEl.textContent = selLabel || (isGameMode ? 'Auto' : 'Full desktop');
  const card = document.getElementById('selectedTargetCard');
  const cardName = document.getElementById('selectedTargetName');
  const cardSub = document.getElementById('selectedTargetSub');
  const cardIcon = document.getElementById('selectedTargetIcon');
  if (card && cardName) {
    card.style.display = selLabel ? 'flex' : 'none';
    if (selLabel) {
      cardName.textContent = selLabel;
      if (cardIcon) {
        if (selProc && selProc.icon) { cardIcon.src = selProc.icon; cardIcon.style.display = 'block'; }
        else { cardIcon.removeAttribute('src'); cardIcon.style.display = 'none'; }
      }
    }
  }

  const detList = document.getElementById('detectedGamesList');
  if (detList) {
    detList.replaceChildren();
    if (detected.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'empty-note';
      empty.textContent = 'No running games detected';
      detList.appendChild(empty);
    } else {
      detected.forEach((g) => {
        const row = document.createElement('div');
        row.className = 'item-row';
        const main = document.createElement('div');
        main.className = 'item-main';
        const nm = document.createElement('div');
        nm.className = 'item-name';
        nm.textContent = g.exe || g.title || '';
        const meta = document.createElement('div');
        meta.className = 'item-meta';
        const tags = [];
        if (g.selected) tags.push('Target');
        if (g.activeCapture) tags.push('Capturing');
        else if (g.hooked) tags.push('Hooked');
        else if (g.captureEligible) tags.push('Game Capture');
        else tags.push('Detected');
        if (g.api) tags.push(g.api);
        if (g.title && g.title !== g.exe) tags.push(g.title);
        meta.textContent = tags.join(' · ');
        main.append(nm, meta);
        row.appendChild(main);
        if (!g.selected && (g.exe || g.pid)) {
          const selBtn = document.createElement('button');
          selBtn.className = 'mini-btn';
          selBtn.textContent = 'Target';
          selBtn.onclick = () => send({ cmd: 'select_target_game', exe: g.exe || '', pid: g.pid || 0 });
          row.appendChild(selBtn);
        }
        if (g.exe && !g.manual) {
          const addBtn = document.createElement('button');
          addBtn.className = 'mini-btn';
          addBtn.textContent = '+ Add';
          addBtn.onclick = () => send({ cmd: 'add_manual_game', exe: g.exe });
          row.appendChild(addBtn);
        }
        detList.appendChild(row);
      });
    }
  }

  const manList = document.getElementById('manualGamesList');
  if (manList) {
    manList.replaceChildren();
    if (manual.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'empty-note';
      empty.textContent = 'No manual games added';
      manList.appendChild(empty);
    } else {
      manual.forEach((exe) => {
        const row = document.createElement('div');
        row.className = 'item-row';
        const main = document.createElement('div');
        main.className = 'item-main';
        const nm = document.createElement('div');
        nm.className = 'item-name';
        nm.textContent = exe;
        const meta = document.createElement('div');
        meta.className = 'item-meta';
        meta.textContent = 'Game Capture list';
        main.append(nm, meta);
        const rmBtn = document.createElement('button');
        rmBtn.className = 'mini-btn danger';
        rmBtn.textContent = 'Remove';
        rmBtn.onclick = () => send({ cmd: 'remove_manual_game', exe });
        row.append(main, rmBtn);
        manList.appendChild(row);
      });
    }
  }
}

function showToast(txt) {
  const el = document.getElementById('ovToast');
  document.getElementById('ovToastTxt').textContent = txt;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), 3200);
}

window.chrome?.webview?.addEventListener('message', (ev) => {
  const s = ev.data;
  if (!s) return;
  lastState = s;
  if (typeof s.overlayOpen === 'boolean') window.__gfSetOpen(s.overlayOpen);
  if (s.toast) showToast(s.toast);

  const isRec = s.recordingState === 2;
  const isPaused = isRec && !!s.paused;

  const driftEl = document.getElementById('ovDrift');
  const driftMs = Number(s.avDriftMs || 0);
  if (isRec && Math.abs(driftMs) >= 50) {
    driftEl.textContent = 'A/V ' + (driftMs > 0 ? '+' : '') + driftMs + 'ms';
    driftEl.className = 'drift-badge show' + (Math.abs(driftMs) >= 250 ? ' bad' : '');
  } else {
    driftEl.className = 'drift-badge';
    driftEl.textContent = '';
  }

  renderProfiles(Array.isArray(s.profiles) ? s.profiles : []);

  const recTile = document.getElementById('ovTileRec');
  recTile.className = 'tile ' + (isRec ? 'rec-live' : 'active');
  document.getElementById('ovRecLbl').innerHTML = isRec ? ('Stop<br/>' + (s.elapsedText || '00:00')) : 'Record';

  const pTile = document.getElementById('ovTilePause');
  const pIcon = document.getElementById('ovPauseIcon');
  const pLbl = document.getElementById('ovPauseLbl');
  if (!isRec) {
    pTile.className = 'tile disabled';
    pIcon.src = '{{PAUSE}}';
    pLbl.textContent = 'Pause';
  } else if (isPaused) {
    pTile.className = 'tile paused';
    pIcon.src = '{{PLAY}}';
    pLbl.textContent = 'Resume';
  } else {
    pTile.className = 'tile active';
    pIcon.src = '{{PAUSE}}';
    pLbl.textContent = 'Pause';
  }

  const repTile = document.getElementById('ovTileReplay');
  const repLbl = document.getElementById('ovReplayLbl');
  repTile.className = 'tile' + (s.replayEnabled ? ' active' : '');
  repLbl.innerHTML = (isRec && s.replayEnabled) ? 'Save<br/>Replay' : (s.replayEnabled ? 'Replay<br/>Armed' : 'Instant<br/>Replay');

  const readyPill = document.getElementById('ovReadyPill');
  const stateTxt = document.getElementById('ovStateTxt');
  const readiness = (s.recorderStatus || 'initializing').toLowerCase();
  if (isPaused) {
    readyPill.className = 'ready-pill paused';
    stateTxt.textContent = 'PAUSED';
    readyPill.title = 'Recording paused';
  } else if (isRec) {
    readyPill.className = 'ready-pill rec';
    stateTxt.textContent = s.elapsedText || '00:00';
    readyPill.title = 'Recording active';
  } else if (readiness === 'ready') {
    readyPill.className = 'ready-pill on';
    stateTxt.textContent = '';
    readyPill.title = s.recorderStatusDetail || 'Recorder ready';
  } else if (readiness === 'error') {
    readyPill.className = 'ready-pill err';
    stateTxt.textContent = 'Error';
    readyPill.title = s.recorderStatusDetail || 'Recorder error';
  } else {
    readyPill.className = 'ready-pill init';
    stateTxt.textContent = 'Setup';
    readyPill.title = s.recorderStatusDetail || 'Initializing recorder...';
  }

  setDdValue('ddQuality', 'lblQuality', (s.qualityPreset || 'original').toLowerCase(),
    { original: 'Original (Max)', high: 'High (Quality)', balanced: 'Balanced', fast: 'Fast (Smooth)' });
  const fpsVal = (s.fps || 'original').toLowerCase();
  const fpsLabels = { original: 'Original', '30': '30 FPS', '60': '60 FPS', '120': '120 FPS', '240': '240 FPS' };
  if (!fpsLabels[fpsVal] && /^\d+$/.test(fpsVal)) fpsLabels[fpsVal] = fpsVal + ' FPS';
  setDdValue('ddFps', 'lblFps', fpsVal, fpsLabels);
  setDdValue('ddRes', 'lblRes', (s.resolution || 'native').toLowerCase(),
    { native: 'Original', '2160p': '2160p (4K)', '1440p': '1440p (2K)', '1080p': '1080p (FHD)', '720p': '720p (HD)' });

  const isAutoBr = !!s.bitrateAuto;
  document.getElementById('btnAutoBr').classList.toggle('on', isAutoBr);
  const smartBr = parseInt(s.smartBitrateMbps || 0, 10);
  const hasValidSmart = smartBr > 2;
  const br = hasValidSmart ? smartBr : parseInt(s.bitrateMbps || 75, 10);
  const brRange = document.getElementById('ovBrRange');
  // Never fight the user's drag: a 1 s state tick used to snap the thumb back
  // to the stored value mid-gesture.
  if (brRange.dataset.busy !== '1' && document.activeElement !== brRange) {
    brRange.value = Math.min(250, Math.max(10, br));
  }
  document.getElementById('ovBrVal').textContent = isAutoBr ? (hasValidSmart ? ('Auto ' + smartBr + 'M') : 'Smart Auto') : (br + ' Mbps');

  setDdValue('ddReplaySec', 'lblReplaySec', String(s.replaySeconds || 30),
    { '15': '15 Seconds', '30': '30 Seconds', '60': '60 Seconds', '120': '120 Seconds' });

  const setSw = (id, txtId, on) => {
    document.getElementById(id).classList.toggle('on', !!on);
    document.getElementById(txtId).textContent = on ? 'ON' : 'OFF';
  };
  setSw('ovSys', 'ovSysTxt', s.systemAudio);
  setSw('ovMic', 'ovMicTxt', s.micAudio);

  if (!listeningBtn) {
    document.getElementById('hkBtnRec').textContent = s.hkRecord || 'F9';
    document.getElementById('hkBtnPause').textContent = s.hkPauseResume || 'CTRL+P';
    document.getElementById('hkBtnOv').textContent = s.hkSideOverlay || 'ALT+Z';
    document.getElementById('hkBtnRep').textContent = s.hkSaveReplay || 'ALT+F10';
    document.getElementById('hkBtnShot').textContent = s.hkScreenshot || 'CTRL+0';
    document.getElementById('hkBtnReg').textContent = s.hkRegionShot || 'CTRL+SHIFT+S';
  }

  document.getElementById('ovHotkeyPill').textContent = (s.hkSideOverlay || 'ALT+Z').replace(/\+/g, ' + ');
  document.getElementById('ovUpdatePill').classList.toggle('show', !!s.updateReady);
  document.getElementById('ovUpdateVer').textContent = s.updateVersion || '';
  const syncVolume = (sliderId, valueId, value) => {
    const slider = document.getElementById(sliderId);
    if (!slider || typeof value !== 'number') return;
    if (slider.dataset.busy === '1' || document.activeElement === slider) return;
    slider.value = value;
    document.getElementById(valueId).textContent = value + '%';
  };
  syncVolume('ovSysVol', 'ovSysVolVal', s.sysVol);
  syncVolume('ovMicVol', 'ovMicVolVal', s.micVol);
  document.getElementById('ovFootKeys').textContent =
    (s.hkRecord || 'F9') + ' Rec · ' + (s.hkPauseResume || 'Ctrl+P') + ' Pause · ' + (s.hkScreenshot || 'Ctrl+0') + ' Shot';

  renderRecentClips(s.recentClips);
  renderGamesUi(s);
});
send({ cmd: 'ready' });
</script>
</body>
</html>)HTML";
    return detail::Utf8ToWideHtml(std::move(html));
}

}
