// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings: one segmented control per choice, in groups, every choice in view. The card beside them
// says what the focused choice does and, for the picture, how much of the network it takes.
import {useState} from 'react';
import {View, Text, motion, AnimatePresence, transitions} from '@ps5-react/core';
import {Icon, Segmented} from '../ui/kit.jsx';
import {rise} from '../../ui.jsx';
import {ABOUT, OPTIONS, ROWS, lockedLive, option} from '../../settings.js';
import {t} from '../../strings.js';
import {COLOR, ROSE, VIOLET, px} from '../theme.js';

const GIGABIT = 940;  // usable wired gigabit, Mbps
const WIFI = 200;     // a good Wi-Fi 5/6 link in practice, Mbps

function Row({row, value, dim, onPick, onFocusRow}) {
  return (
    <View className="flex-row items-center h-[58px] px-[20px] gap-[14px] rounded-2xl bg-panel/70 border border-white/10">
      <Icon name={row.icon} size={20} color={COLOR.soft} />
      <Text className="w-[120px] font-semi text-[16px] text-snow">{t(row.label)}</Text>
      <Segmented options={OPTIONS[row.key]} value={value} width={row.width} keyPrefix={`setting:${row.key}`}
        dim={dim} onPick={v => onPick(row.key, v)} onFocusAny={() => onFocusRow(row.key)} />
    </View>
  );
}

/** How much of a wired gigabit and of good Wi-Fi the chosen bitrate takes. */
function Meter({mbps}) {
  const share = Math.min(1, mbps / GIGABIT);
  const wifi = Math.min(1, mbps / WIFI);
  const bar = (fraction, label, note) => (
    <View className="gap-[6px]">
      <View className="flex-row justify-between">
        <Text className="font-semi text-[13px] text-soft">{t(label)}</Text>
        <Text className="font-semi text-[13px] text-muted">{note}</Text>
      </View>
      <View className="h-[8px] rounded-full bg-white/10 overflow-hidden">
        <View className="h-full rounded-full" style={{width: `${Math.max(2, Math.round(fraction * 100))}%`,
          backgroundGradient: {type: 'linear', angle: 90, stops: [{color: ROSE, offset: 0}, {color: VIOLET, offset: 1}]}}} />
      </View>
    </View>
  );
  return (
    <View className="gap-[14px]">
      {bar(share, 'Wired', `${Math.max(1, Math.round(share * 100))}%`)}
      {bar(wifi, 'Wi-Fi', wifi >= 0.75 ? t('Tight') : `${Math.max(1, Math.round(wifi * 100))}%`)}
    </View>
  );
}

function About({rowKey, settings}) {
  const row = ROWS.find(r => r.key === rowKey) || ROWS[0];
  const about = ABOUT[row.key];
  const value = settings[row.key];
  const picture = row.group === 'Picture';
  return (
    <View className="rounded-3xl bg-panel/75 border border-white/10 overflow-hidden w-[400px] p-[28px] gap-[18px]">
      <AnimatePresence mode="wait">
        <motion.View key={`${row.key}:${value}`} className="gap-[16px]" initial={{opacity: 0, y: 6}} animate={{opacity: 1, y: 0}}
          exit={{opacity: 0, transition: transitions.exit}} transition={{type: 'tween', duration: 0.18, ease: 'easeOut'}}>
          <View className="flex-row items-center gap-[14px]">
            <View className="w-[56px] h-[56px] rounded-2xl items-center justify-center"
              style={{backgroundGradient: {type: 'linear', angle: 135, stops: [{color: ROSE, offset: 0}, {color: VIOLET, offset: 1}]}}}>
              <Icon name={row.icon} size={28} color={COLOR.white} />
            </View>
            <View>
              <Text className="font-semi text-[13px] text-muted">{t(about.title)}</Text>
              <Text className="font-display text-[28px] text-snow">{t(option(row.key, value).label)}</Text>
            </View>
          </View>
          {about.text[value] ? <Text className="font-inter text-[16px] text-soft leading-[24px]">{t(about.text[value])}</Text> : null}
        </motion.View>
      </AnimatePresence>
      {picture ? (
        <View className="pt-[16px] border-t border-white/10">
          <Meter mbps={settings.bitrate} />
        </View>
      ) : null}
    </View>
  );
}

export function SettingsScreen({engine, settings, onPick}) {
  const [rowKey, setRowKey] = useState('resolution');
  const live = engine.phase === 'live' || engine.phase === 'starting';
  return (
    <View className="absolute inset-0 flex-row gap-[40px]">
      <View className="w-[712px] gap-[10px] pt-[8px]">
        {ROWS.map(row => (
          <motion.View key={row.key} variants={rise}>
            <Row row={row} value={settings[row.key]} dim={live && lockedLive(row.key)} onPick={onPick} onFocusRow={setRowKey} />
          </motion.View>
        ))}
      </View>
      <motion.View variants={rise} className="gap-[16px] pt-[34px]">
        <About rowKey={rowKey} settings={settings} />
        {live ? (
          <View className="flex-row items-center gap-[10px] w-[400px] px-[18px] h-[48px] rounded-2xl border-2"
            style={{borderColor: '#ff3b5c88', backgroundColor: '#ff3b5c1f'}}>
            <Icon name="lock" size={18} color="#ffb3c6" />
            <Text className="font-semi text-[14px] text-snow">{t('Stop the stream to change settings')}</Text>
          </View>
        ) : null}
      </motion.View>
    </View>
  );
}
