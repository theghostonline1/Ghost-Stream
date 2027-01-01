// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stream: the route across the top (this PS5 on the left, the Mac viewer and OBS on the right, packets
// running along the lines while live, the state in the middle), and three tiles under it: start or
// stop, the picture (opens Settings), and how to watch or the live numbers.
import {memo, useState} from 'react';
import {View, Text, Svg, Path, motion} from '@ps5-react/core';
import {Icon, LiveDot, Spark} from '../ui/kit.jsx';
import {useHalo} from '../ui/stage.jsx';
import {FocusLight, rise} from '../../ui.jsx';
import {option} from '../../settings.js';
import {t} from '../../strings.js';
import {COLOR, LIVE, ROSE, VIOLET, px} from '../theme.js';

function title({phase, viewer, engineUp}) {
  if (!engineUp) return 'Starting the engine';
  if (phase === 'live') return 'Live';
  if (phase === 'starting') return 'Starting';
  if (phase === 'ready') return viewer ? 'Viewer connected' : 'OBS connected';
  return 'No viewer yet';
}

const resLabel = h => (h >= 2160 ? '4K' : h ? `${h}p` : '');

// --- the route -----------------------------------------------------------------------------------

const W = 1152, H = 270;
const SRC = {x: 48, y: 56, w: 116, h: 116};
const DST = [{x: W - 48 - 286, y: 36, w: 286, h: 82}, {x: W - 48 - 286, y: 150, w: 286, h: 82}];
const from = {x: SRC.x + SRC.w, y: SRC.y + SRC.h / 2};
const ends = DST.map(d => ({x: d.x, y: d.y + d.h / 2}));
// The lines' own box: just the span they cross (a smaller SVG raster).
const LINES = {x: from.x - 4, y: Math.min(from.y, ...ends.map(e => e.y)) - 4,
  w: Math.max(...ends.map(e => e.x)) - from.x + 8, h: Math.max(from.y, ...ends.map(e => e.y)) - Math.min(from.y, ...ends.map(e => e.y)) + 8};

/** Packets running from this PS5 to one destination, again and again. */
const Packets = memo(function Packets({to, color}) {
  const dx = to.x - from.x - 12, dy = to.y - from.y;
  return [0, 0.55, 1.1, 1.65].map(delay => (
    <motion.View key={delay} className="absolute" style={{left: px(from.x - 7), top: px(from.y - 7), width: px(14), height: px(14)}}
      initial={{x: 0, y: 0}} animate={{x: dx, y: dy}}
      transition={{type: 'tween', ease: 'linear', duration: 2.2, delay, repeat: Infinity, repeatType: 'loop'}}>
      <View className="absolute inset-0 rounded-full" style={{backgroundColor: `${color}55`}} />
      <View className="absolute rounded-full bg-white" style={{left: px(4), top: px(4), width: px(6), height: px(6)}} />
    </motion.View>
  ));
});

function Destination({box, icon, name, status, state}) {
  const lit = state === 'live', on = state !== 'off';
  return (
    <View className="absolute flex-row items-center gap-[14px] px-[16px] rounded-2xl border-2"
      style={{left: px(box.x), top: px(box.y), width: px(box.w), height: px(box.h),
        backgroundColor: on ? '#1f1a3acc' : '#14122488', borderColor: lit ? ROSE : on ? '#ffffff33' : '#ffffff14'}}>
      <View className="w-[48px] h-[48px] rounded-xl items-center justify-center"
        style={{backgroundColor: lit ? `${ROSE}33` : on ? '#ffffff14' : '#ffffff08'}}>
        <Icon name={icon} size={26} color={lit ? '#ffd0dc' : on ? COLOR.snow : COLOR.muted} />
      </View>
      <View className="flex-1">
        <Text className={on ? 'font-heavy text-[16px] text-snow' : 'font-heavy text-[16px] text-muted'}>{t(name)}</Text>
        <Text numberOfLines={1} className="font-mid text-[14px]" style={{color: lit ? '#ffb3c6' : on ? COLOR.soft : COLOR.muted}}>{t(status)}</Text>
      </View>
    </View>
  );
}

function Route(engine) {
  const {phase, viewer, obs, consoleIp} = engine;
  const live = phase === 'live';
  const states = [viewer ? (live ? 'live' : 'on') : 'off', obs?.connected ? (live ? 'live' : 'on') : 'off'];
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden" style={{width: px(W), height: px(H)}}>
      <View className="absolute" pointerEvents="none" style={{left: px(LINES.x), top: px(LINES.y), width: px(LINES.w), height: px(LINES.h)}}>
        <Svg width={px(LINES.w)} height={px(LINES.h)} viewBox={`0 0 ${LINES.w} ${LINES.h}`}>
          {ends.map((to, i) => (
            <Path key={i} d={`M${from.x - LINES.x} ${from.y - LINES.y} L${to.x - LINES.x} ${to.y - LINES.y}`} fill="none" strokeLinecap="round"
              stroke={states[i] === 'live' ? ROSE : states[i] === 'on' ? '#b9a6ff' : '#ffffff22'}
              strokeWidth={states[i] === 'off' ? 2 : 3} />
          ))}
        </Svg>
      </View>
      {ends.map((to, i) => (states[i] === 'live' ? <Packets key={i} to={to} color={i ? VIOLET : ROSE} /> : null))}
      <View className="absolute items-center" style={{left: px(SRC.x - 24), top: px(SRC.y), width: px(SRC.w + 48)}}>
        <View className="items-center justify-center rounded-3xl border-2"
          style={{width: px(SRC.w), height: px(SRC.h), borderColor: live ? ROSE : '#ffffff33',
            backgroundGradient: {type: 'linear', angle: 135, stops: live
              ? [{color: '#ff4d7d55', offset: 0}, {color: '#7a4dff55', offset: 1}]
              : [{color: '#2a2450', offset: 0}, {color: '#1a1733', offset: 1}]}}}>
          <Icon name="ps5" size={54} color={COLOR.white} />
        </View>
        <Text className="font-heavy text-[15px] text-snow mt-[10px]">{t('This PS5')}</Text>
        <Text className="font-mid text-[13px] text-muted">{consoleIp || '—'}</Text>
      </View>
      <View className="absolute flex-row items-center justify-center gap-[14px]" style={{left: px(240), width: px(560), top: px(26)}}>
        {live ? <LiveDot size={14} /> : null}
        <Text className="font-display text-[40px] text-snow tracking-[-0.5px]">{t(title(engine))}</Text>
      </View>
      <Destination box={DST[0]} icon="laptop" name="Mac viewer" state={states[0]}
        status={viewer ? (live ? 'Watching' : viewer.ip) : 'Not open'} />
      <Destination box={DST[1]} icon="record" name="OBS" state={states[1]}
        status={obs?.connected ? (live ? 'Receiving' : 'Connected') : 'Not added'} />
    </View>
  );
}

// --- the tiles -----------------------------------------------------------------------------------

function ActionTile({live, onPress}) {
  const [focused, setFocused] = useState(false);
  useHalo('action', live ? LIVE : ROSE, 24);
  const look = live
    ? {backgroundColor: focused ? '#3a2340' : '#271a33', borderWidth: px(2), borderColor: focused ? LIVE : '#5a2a44'}
    : {backgroundGradient: {type: 'linear', angle: 125, stops: focused
      ? [{color: '#ff7a9d', offset: 0}, {color: '#9a74ff', offset: 1}]
      : [{color: ROSE, offset: 0}, {color: VIOLET, offset: 1}]}};
  return (
    <View focusKey="action" onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="w-[360px] h-[184px] rounded-3xl p-[26px] justify-between" style={look}>
      {live
        ? <View className="w-[56px] h-[56px] rounded-full items-center justify-center" style={{backgroundColor: `${LIVE}33`}}>
            <View className="w-[22px] h-[22px] rounded-[5px]" style={{backgroundColor: LIVE}} />
          </View>
        : <Icon name="signal" size={52} color={COLOR.white} />}
      <Text className="font-display text-[30px] text-white tracking-[-0.3px]">{t(live ? 'Stop streaming' : 'Start streaming')}</Text>
      {focused ? <FocusLight color="#ffffff" radius={px(24)} /> : null}
    </View>
  );
}

function PictureTile({settings, stream, onPress}) {
  useHalo('go-settings', VIOLET, 24);
  const res = stream ? resLabel(stream.height) : option('resolution', settings.resolution).label;
  const fps = stream ? stream.fps : settings.fps;
  const codec = (stream ? stream.codec : settings.codec) === 'hevc' ? 'HEVC' : 'H.264';
  const mbps = stream ? stream.bitrate : settings.bitrate;
  const screen = (stream ? stream.capture : settings.capture) !== 'pattern';
  return (
    <View focusKey="go-settings" onPress={onPress}
      className="w-[360px] h-[184px] rounded-3xl bg-panel/75 border-2 border-white/10 focused:border-snow p-[26px] justify-between">
      <Icon name="sliders" size={30} color="#ffc2d1" />
      <View className="gap-[4px]">
        <View className="flex-row items-center gap-[12px]">
          <Text className="font-display text-[30px] text-snow">{res}</Text>
          <View className="w-[7px] h-[7px] rounded-full bg-rose" />
          <Text className="font-display text-[30px] text-snow">{`${fps} fps`}</Text>
        </View>
        <Text className="font-semi text-[16px] text-soft">{`${codec} · ${mbps} Mbps · ${t(screen ? 'game audio' : 'test pattern')}`}</Text>
      </View>
    </View>
  );
}

function Metric({value, unit, label}) {
  return (
    <View className="gap-[2px]">
      <View className="flex-row items-end gap-[5px]">
        <Text className="font-display text-[28px] text-snow">{value}</Text>
        <Text className="font-semi text-[14px] text-muted mb-[5px]">{unit}</Text>
      </View>
      <Text className="font-mid text-[13px] text-muted">{t(label)}</Text>
    </View>
  );
}

function NumbersTile({stats, history}) {
  const mbps = stats.mbps >= 10 ? String(Math.round(stats.mbps)) : stats.mbps.toFixed(1);
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden flex-1 h-[184px] p-[26px] justify-between">
      <View className="flex-row justify-between">
        <Metric value={stats.fps.toFixed(1)} unit="fps" label="Frame rate" />
        <Metric value={stats.latencyMs == null ? '–' : String(Math.round(stats.latencyMs))} unit="ms" label="Latency" />
        <Metric value={mbps} unit="Mbps" label="Bitrate" />
      </View>
      <Spark values={history.mbps} width={330} height={52} count={48} />
    </View>
  );
}

function WatchTile({consoleIp}) {
  const row = (icon, name, value) => (
    <View className="flex-row items-center gap-[14px]">
      <View className="w-[44px] h-[44px] rounded-xl items-center justify-center bg-white/10">
        <Icon name={icon} size={22} color="#ffc2d1" />
      </View>
      <View className="flex-1">
        <Text className="font-heavy text-[15px] text-snow">{t(name)}</Text>
        <Text numberOfLines={1} className="font-mid text-[13px]" style={{color: '#ffd0dc'}}>{value}</Text>
      </View>
    </View>
  );
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden flex-1 h-[184px] px-[26px] justify-center gap-[18px]">
      {row('laptop', 'Mac viewer', './ps5stream-view')}
      {row('record', 'OBS media source', `http://${consoleIp || t('<console-ip>')}:9963/stream.ts`)}
    </View>
  );
}

export function StreamScreen({engine, settings, onGo}) {
  const {phase, stats, history, consoleIp, start, stop} = engine;
  const live = phase === 'live' || phase === 'starting';
  return (
    <View className="absolute inset-0 gap-[22px]">
      <motion.View variants={rise}>
        <Route {...engine} />
      </motion.View>
      <motion.View variants={rise} className="flex-row gap-[22px]">
        <ActionTile live={live} onPress={live ? stop : start} />
        <PictureTile settings={settings} stream={engine.stream} onPress={() => onGo('settings')} />
        {phase === 'live' && stats ? <NumbersTile stats={stats} history={history} /> : <WatchTile consoleIp={consoleIp} />}
      </motion.View>
    </View>
  );
}
