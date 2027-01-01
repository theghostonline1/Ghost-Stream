// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The top of every screen (Ghost Store's and Ghost VR's): the mark and the wordmark, the tabs with
// their icons in a glass bar, the open tab ringed by a slowly turning rose to violet band, then the
// stream's state and the clock. Focusing a tab opens it, Cross or Down enters it; L1/R1 switch tabs
// from anywhere.
import {memo, useEffect, useState} from 'react';
import {View, Text, Image, FocusScope, Animated, Easing, useAnimatedValue, motion, transitions} from '@ps5-react/core';
import {SMALL_MARK, WORD_PARTS} from '../../art.js';
import {t} from '../../strings.js';
import markSmall from '../../assets/mark-small.png';
import wordGhost from '../../assets/word-ghost.png';
import wordStream from '../../assets/word-stream.png';
import wordStreamFade from '../../assets/word-stream-fade.png';
import {Icon, LiveDot} from './kit.jsx';
import {COLOR, LIVE, ROSE, VIOLET, px} from '../theme.js';

export const TABS = [
  {key: 'stream', label: 'Stream', icon: 'signal'},
  {key: 'settings', label: 'Settings', icon: 'sliders'},
  {key: 'stats', label: 'Stats', icon: 'stats'},
  {key: 'connect', label: 'Connect', icon: 'laptop'},
];
const TAB_W = 118, GAP = 4;
const STEP = TAB_W + GAP;
const RING = ['#ff7a9d', ROSE, '#c04dd8', VIOLET, '#a08aff', '#ff7a9d'];
const ring = {type: 'conic', width: 3, stops: RING.map((color, i) => ({color, offset: i / (RING.length - 1)}))};

function Brand() {
  const {ghost, stream, streamLeft} = WORD_PARTS;
  return (
    <View className="flex-row items-center gap-[12px]">
      <Image source={markSmall} style={{width: SMALL_MARK, height: SMALL_MARK}} />
      <View style={{width: streamLeft + stream[0], height: ghost[1]}}>
        <Image source={wordGhost} style={{position: 'absolute', left: 0, top: 0, width: ghost[0], height: ghost[1], tintColor: COLOR.snow}} />
        <Image source={wordStream} style={{position: 'absolute', left: streamLeft, top: 0, width: stream[0], height: stream[1], tintColor: VIOLET}} />
        <Image source={wordStreamFade} style={{position: 'absolute', left: streamLeft, top: 0, width: stream[0], height: stream[1], tintColor: ROSE}} />
      </View>
    </View>
  );
}

function clockText() {
  const now = new Date();
  return `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}`;
}

function Clock() {
  const [now, setNow] = useState(clockText);
  useEffect(() => {
    const id = setInterval(() => setNow(clockText()), 15000);
    return () => clearInterval(id);
  }, []);
  return <Text className="font-semi text-[18px] text-snow">{now}</Text>;
}

export function duration(sec) {
  const s = Math.max(0, Math.floor(sec || 0));
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
  return h ? `${h}:${String(m).padStart(2, '0')}:${String(r).padStart(2, '0')}` : `${m}:${String(r).padStart(2, '0')}`;
}

// `language` is only there to redraw the memoized text when it changes.
/** LIVE with the breathing dot and the time on air, or the quiet state. */
const StatusPill = memo(function StatusPill({phase, liveSec}) {
  if (phase === 'live') {
    return (
      <View className="flex-row items-center gap-[9px] h-[40px] pl-[14px] pr-[16px] rounded-full border-2"
        style={{backgroundColor: `${LIVE}26`, borderColor: `${LIVE}aa`}}>
        <LiveDot size={10} />
        <Text className="font-heavy text-[14px] tracking-[2px]" style={{color: '#ffd6de'}}>{t('LIVE')}</Text>
        <Text className="font-semi text-[14px] text-snow">{duration(liveSec)}</Text>
      </View>
    );
  }
  const label = phase === 'starting' ? 'STARTING' : phase === 'ready' ? 'READY' : 'WAITING';
  const dot = phase === 'ready' ? COLOR.good : phase === 'starting' ? COLOR.warn : COLOR.muted;
  return (
    <View className="flex-row items-center gap-[9px] h-[40px] px-[16px] rounded-full bg-ink/60 border border-white/10">
      <View className="w-[9px] h-[9px] rounded-full" style={{backgroundColor: dot}} />
      <Text className="font-heavy text-[13px] text-soft tracking-[2px]">{t(label)}</Text>
    </View>
  );
});

function Pill({focused}) {
  const angle = useAnimatedValue(0);
  useEffect(() => {
    const run = Animated.loop(Animated.timing(angle, {toValue: 360, duration: 9000, easing: Easing.linear}));
    run.start();
    return () => run.stop();
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <View className="absolute inset-0">
      <View className="absolute inset-0" style={{borderRadius: px(21), backgroundColor: focused ? '#33244f' : '#241c3c'}} />
      <Animated.View pointerEvents="none" style={{position: 'absolute', left: 0, top: 0, right: 0, bottom: 0,
        borderRadius: px(21), borderGradient: ring, borderGradientAngle: angle}} />
    </View>
  );
}

const Tab = memo(function Tab({tab, open, onFocus, onBlur, onEnter}) {
  // The first tab takes focus when the app opens, so L1/R1 and Down work from the first press.
  return (
    <View focusKey={`tab:${tab.key}`} autoFocus={tab.key === TABS[0].key} onFocus={() => onFocus(tab.key)} onBlur={() => onBlur(tab.key)}
      onPress={onEnter} className="h-[42px] flex-row items-center justify-center gap-[8px]" style={{width: px(TAB_W)}}>
      <Icon name={tab.icon} size={18} color={open ? COLOR.white : COLOR.muted} />
      <Text className={open ? 'font-semi text-[15px] text-white' : 'font-semi text-[15px] text-muted'}>{t(tab.label)}</Text>
    </View>
  );
});

export const TopBar = memo(function TopBar({tab, inTabs, onSelect, onEnter, phase, liveSec, language}) {
  const [focused, setFocused] = useState(null);
  const enter = key => { setFocused(key); onSelect(key); };
  const leave = key => setTimeout(() => setFocused(current => (current === key ? null : current)), 0);
  const index = Math.max(0, TABS.findIndex(item => item.key === tab));
  return (
    <>
      <View className="absolute left-0 right-0 top-0 h-[120px] bg-gradient-to-b from-ink/80 via-ink/35 to-transparent" pointerEvents="none" />
      <View className="absolute left-[64px] right-[64px] top-[24px] h-[54px] flex-row items-center gap-[12px]">
        <Brand />
        <View className="w-[26px]" />
        <FocusScope focusKey="tabs" wrap>
          <View className="relative flex-row p-[5px] rounded-full bg-ink/55 border border-white/10" style={{gap: px(GAP)}}>
            <motion.View className="absolute top-[5px] left-[5px] h-[42px]" style={{width: px(TAB_W)}}
              initial={false} animate={{x: index * STEP}} transition={transitions.focus}>
              <Pill focused={Boolean(focused) && inTabs} />
            </motion.View>
            {TABS.map(item => (
              <Tab key={item.key} tab={item} open={item.key === tab} onFocus={enter} onBlur={leave} onEnter={onEnter} language={language} />
            ))}
          </View>
        </FocusScope>
        <View className="flex-1" />
        <StatusPill phase={phase} liveSec={liveSec} language={language} />
        <View className="w-[6px]" />
        <Clock />
      </View>
    </>
  );
});
