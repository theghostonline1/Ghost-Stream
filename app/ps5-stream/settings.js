// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stream settings: the choices each Settings row offers, what each one means, and their persistence.
import {FileSystem} from '@ps5-react/core';

const FILE = `${FileSystem.dataDir}/settings.json`;

// `seg` is the segment label in Settings, `label` the long form the Stream chips show.
export const OPTIONS = {
  resolution: [
    {value: '2160p', seg: '4K', label: '4K', size: [3840, 2160]},
    {value: '1440p', seg: '1440p', label: '1440p', size: [2560, 1440]},
    {value: '1080p', seg: '1080p', label: '1080p', size: [1920, 1080]},
    {value: '720p', seg: '720p', label: '720p', size: [1280, 720]},
  ],
  fps: [
    {value: 60, seg: '60 fps', label: '60 fps'},
    {value: 30, seg: '30 fps', label: '30 fps'},
  ],
  codec: [
    {value: 'hevc', seg: 'HEVC', label: 'HEVC'},
    {value: 'h264', seg: 'H.264', label: 'H.264'},
  ],
  bitrate: [
    {value: 20, seg: '20 Mbps', label: '20 Mbps'},
    {value: 40, seg: '40 Mbps', label: '40 Mbps'},
    {value: 80, seg: '80 Mbps', label: '80 Mbps'},
    {value: 150, seg: '150 Mbps', label: '150 Mbps'},
  ],
  capture: [
    {value: 'any', seg: 'The screen', label: 'The screen'},
    {value: 'pattern', seg: 'Test pattern', label: 'Test pattern'},
  ],
  viewer: [
    {value: 'auto', seg: 'First to connect', label: 'First to connect'},
    {value: 'last', seg: 'Last used', label: 'Last used'},
  ],
  language: [
    {value: 'auto', seg: 'Automatic', label: 'Automatic'},
    {value: 'en', seg: 'English', label: 'English'},
    {value: 'pt', seg: 'Português', label: 'Português'},
  ],
};

// The rows, in the order Settings shows them, grouped; segment width in logical px.
export const ROWS = [
  {key: 'resolution', label: 'Resolution', group: 'Picture', icon: 'picture', width: 92},
  {key: 'fps', label: 'Frame rate', group: 'Picture', icon: 'speed', width: 104},
  {key: 'codec', label: 'Codec', group: 'Picture', icon: 'layers', width: 104},
  {key: 'bitrate', label: 'Bitrate', group: 'Picture', icon: 'gauge', width: 104},
  {key: 'capture', label: 'Source', group: 'Source', icon: 'signal', width: 140},
  {key: 'viewer', label: 'Viewer', group: 'Viewer', icon: 'laptop', width: 160},
  {key: 'language', label: 'Language', group: 'App', icon: 'globe', width: 120},
];

// What a choice does, where that isn't obvious from its name. Short, or nothing.
export const ABOUT = {
  resolution: {title: 'Resolution', text: {'2160p': 'Needs a 4K TV output. On a smaller output it streams 1080p.'}},
  fps: {title: 'Frame rate', text: {30: 'Half the data of 60 fps.'}},
  codec: {title: 'Codec', text: {hevc: 'About half the bitrate of H.264 for the same picture.', h264: 'For older software that can\'t play HEVC.'}},
  bitrate: {title: 'Bitrate', text: {150: 'The most the encoder takes. Use a cable.'}},
  capture: {title: 'Source', text: {any: 'The TV picture and the game audio, on the console\'s video encoder.',
    pattern: 'A moving test picture encoded on the CPU, no audio.'}},
  viewer: {title: 'Viewer', text: {auto: 'The first Mac to connect gets the stream.', last: 'The Mac used last time gets it back.'}},
  language: {title: 'Language', text: {auto: 'The console\'s language, or English if the app isn\'t translated to it.'}},
};

export const DEFAULTS = {resolution: '2160p', fps: 60, codec: 'hevc', bitrate: 40, capture: 'any', viewer: 'auto', language: 'auto'};

/** Whether a setting can't change while streaming: all but the app's own language. */
export const lockedLive = key => key !== 'language';

export function option(key, value) {
  return OPTIONS[key].find(o => o.value === value) || OPTIONS[key][0];
}

export function loadSettings() {
  try {
    if (!FileSystem.exists(FILE)) return DEFAULTS;
    const saved = JSON.parse(FileSystem.readFile(FILE));
    const out = {...DEFAULTS};
    for (const key of Object.keys(DEFAULTS)) {
      if (OPTIONS[key].some(o => o.value === saved[key])) out[key] = saved[key];
    }
    return out;
  } catch (err) {
    console.warn(`settings: ${err.message}`);
    return DEFAULTS;
  }
}

export function saveSettings(settings) {
  try {
    FileSystem.writeFile(FILE, JSON.stringify(settings));
  } catch (err) {
    console.warn(`settings: ${err.message}`);
  }
}
