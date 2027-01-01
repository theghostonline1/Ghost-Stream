// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stats: the three numbers that matter with their last 30 seconds, where the latency goes (capture
// and encode on the console, the network, decode and show on the Mac), and the counters. Plain
// redraws while live, no tweens.
import {View, Text, motion} from '@ps5-react/core';
import {Icon, Spark} from '../ui/kit.jsx';
import {rise} from '../../ui.jsx';
import {t} from '../../strings.js';
import {COLOR, ROSE, VIOLET, px} from '../theme.js';

const DECODE = '#5ad1ff';

function Hero({icon, label, value, unit, values, max, focusKey}) {
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden w-[365px] h-[196px] p-[24px] justify-between">
      <View className="flex-row items-center gap-[10px]">
        <Icon name={icon} size={20} color="#ffc2d1" />
        <Text className="font-semi text-[15px] text-soft">{t(label)}</Text>
      </View>
      <View className="flex-row items-end gap-[8px]">
        {value == null
          ? <View className="w-[40px] h-[7px] rounded-full bg-white/30 mb-[22px]" />
          : <Text className="font-display text-[54px] text-snow leading-[58px]">{value}</Text>}
        <Text className="font-semi text-[18px] text-muted mb-[9px]">{unit}</Text>
      </View>
      <Spark values={values} width={316} height={36} max={max} />
    </View>
  );
}

function Segment({ms, total, color}) {
  if (!(ms > 0) || !(total > 0)) return null;
  const pct = Math.max(1.5, Math.min(100, (ms / total) * 100));
  return <View className="h-full" style={{width: `${pct.toFixed(1)}%`, backgroundColor: color}} />;
}

function Legend({color, label, ms}) {
  return (
    <View className="flex-row items-center gap-[10px]">
      <View className="w-[12px] h-[12px] rounded-[4px]" style={{backgroundColor: color}} />
      <Text className="font-semi text-[14px] text-soft">{t(label)}</Text>
      <Text className="font-heavy text-[14px] text-snow">{ms == null ? '–' : `${ms.toFixed(1)} ms`}</Text>
    </View>
  );
}

function Pipeline({stats}) {
  const encode = stats?.encodeMs || 0;
  const network = stats?.rttMs ? stats.rttMs / 2 : 0;
  const total = stats?.latencyMs || 0;
  const rest = total ? Math.max(0, total - encode - network) : null;
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden h-[150px] px-[28px] py-[22px] justify-between">
      <View className="flex-row items-center justify-between">
        <Text className="font-semi text-[15px] text-soft">{t('Latency')}</Text>
        <Text className="font-heavy text-[15px] text-snow">{total ? `${Math.round(total)} ms` : '—'}</Text>
      </View>
      <View className="h-[14px] flex-row rounded-full overflow-hidden bg-white/10">
        <Segment ms={encode} total={total || encode + network || 1} color={ROSE} />
        <Segment ms={network} total={total || encode + network || 1} color={VIOLET} />
        <Segment ms={rest} total={total || 1} color={DECODE} />
      </View>
      <View className="flex-row gap-[36px]">
        <Legend color={ROSE} label="Capture and encode" ms={stats ? encode : null} />
        <Legend color={VIOLET} label="Network" ms={stats?.rttMs ? network : null} />
        <Legend color={DECODE} label="Decode and show" ms={rest} />
      </View>
    </View>
  );
}

function Counter({label, value}) {
  return (
    <View className="flex-1 gap-[4px]">
      {value == null
        ? <View className="w-[26px] h-[5px] rounded-full bg-white/30 my-[14px]" />
        : <Text className="font-display text-[26px] text-snow">{value}</Text>}
      <Text className="font-mid text-[13px] text-muted">{t(label)}</Text>
    </View>
  );
}

export function StatsScreen({engine}) {
  const {stats, history, stream} = engine;
  const dash = null;
  return (
    <View className="absolute inset-0 gap-[20px] pt-[10px]">
      <motion.View variants={rise} className="flex-row gap-[28px]">
        <Hero icon="speed" label="Frame rate" value={stats ? stats.fps.toFixed(1) : dash} unit="fps"
          values={history.fps} max={stream?.fps || 60} />
        <Hero icon="clock" label="Latency" value={stats?.latencyMs ? String(Math.round(stats.latencyMs)) : dash} unit="ms"
          values={history.latency} />
        <Hero icon="gauge" label="Bitrate" value={stats ? (stats.mbps >= 10 ? String(Math.round(stats.mbps)) : stats.mbps.toFixed(1)) : dash}
          unit="Mbps" values={history.mbps} />
      </motion.View>
      <motion.View variants={rise}>
        <Pipeline stats={stats} />
      </motion.View>
      <motion.View variants={rise}>
        <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden flex-row items-center h-[96px] px-[28px] gap-[20px]">
          <Counter label="Of wired gigabit" value={stats ? `${stats.linkPct.toFixed(1)}%` : dash} />
          <Counter label="Round trip" value={stats?.rttMs ? `${stats.rttMs.toFixed(1)} ms` : dash} />
          <Counter label="Lost packets" value={stats ? String(stats.slicesLost) : dash} />
          <Counter label="Dropped frames" value={stats ? String(stats.dropped) : dash} />
          <Counter label="Frames sent" value={stats ? stats.frames.toLocaleString?.() || String(stats.frames) : dash} />
        </View>
      </motion.View>
    </View>
  );
}
