// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost Stream: the console app of the PS5 stream engine. The splash, then the GPU stage in rose and
// violet behind the top bar's tabs: Stream, Settings, Stats and Connect. Going live brightens the
// stage and turns the controller's light rose.
import {useCallback, useEffect, useRef, useState} from 'react';
import {AppRegistry, View, FocusScope, Sound, motion, AnimatePresence} from '@ps5-react/core';
import {Splash} from './splash.jsx';
import {Hints} from './ui.jsx';
import {useInterfaceSounds, notify as notifySound} from './sounds.js';
import {TopBar, TABS} from './src/ui/topbar.jsx';
import {FocusBridge, focusKey, focusedKey} from './src/ui/focus.jsx';
import {Backdrop, HaloFollower, burstHere, hasStage, light} from './src/ui/stage.jsx';
import {Toast, useToast} from './src/ui/kit.jsx';
import {StreamScreen} from './src/screens/stream.jsx';
import {SettingsScreen} from './src/screens/settings.jsx';
import {StatsScreen} from './src/screens/stats.jsx';
import {ConnectScreen} from './src/screens/connect.jsx';
import {useStreamEngine} from './engine.js';
import {loadSettings, lockedLive, saveSettings} from './settings.js';
import {setLanguage} from './strings.js';
import {ROSE} from './src/theme.js';

const SCREENS = {stream: StreamScreen, settings: SettingsScreen, stats: StatsScreen, connect: ConnectScreen};
const KEYS = TABS.map(t => t.key);

// Full-screen containers only translate; their small children fade through the propagated labels.
const page = {
  hidden: {x: 36},
  shown: {x: 0, transition: {type: 'tween', duration: 0.22, ease: 'easeOut', staggerChildren: 0.045}},
  gone: {x: -24, transition: {type: 'tween', duration: 0.12, ease: 'easeIn'}},
};

function hints(inTabs, tab, phase) {
  if (inTabs) return [['shoulders', 'Switch'], ['cross', 'Open']];
  const live = phase === 'live' || phase === 'starting';
  if (tab === 'stream') return [['cross', live ? 'Stop' : 'Start'], ['circle', 'Back'], ['shoulders', 'Switch']];
  if (tab === 'settings') return [['cross', 'Select'], ['circle', 'Back'], ['shoulders', 'Switch']];
  return [['circle', 'Back'], ['shoulders', 'Switch']];
}

/** Seconds on air: the engine's count, ticking between polls. */
function useLiveSeconds(stream, phase) {
  const [now, setNow] = useState(Date.now());
  const base = useRef({sec: 0, at: Date.now()});
  useEffect(() => { base.current = {sec: stream?.liveSec || 0, at: Date.now()}; }, [stream?.liveSec]);
  useEffect(() => {
    if (phase !== 'live') return undefined;
    const id = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(id);
  }, [phase]);
  return phase === 'live' ? base.current.sec + (now - base.current.at) / 1000 : 0;
}

function Main({engine, settings, onPick}) {
  const [tab, setTab] = useState('stream');
  const [, setFocusTick] = useState(0);  // re-render on moves: the hints follow focus
  const [toast, show] = useToast();
  const Screen = SCREENS[tab];
  const key = focusedKey();
  const inTabs = !key || key.startsWith('tab:');
  const liveSec = useLiveSeconds(engine.stream, engine.phase);
  useInterfaceSounds(() => setFocusTick(t => t + 1));

  useEffect(() => { if (engine.event) show(engine.event.text); }, [engine.event]); // eslint-disable-line react-hooks/exhaustive-deps
  useEffect(() => { light(tab === 'stream' ? 'stream' : 'calm', engine.phase === 'live'); }, [tab, engine.phase]);
  const wasLive = useRef(false);
  useEffect(() => {
    const live = engine.phase === 'live';
    if (live && !wasLive.current) { burstHere(ROSE); try { Sound.play(notifySound); } catch { /* a nicety */ } }
    wasLive.current = live;
  }, [engine.phase]);

  // L1/R1 switch tabs from anywhere by focusing the tab, which opens it.
  const onAction = action => {
    if (action !== 'l1' && action !== 'r1') return false;
    const to = (KEYS.indexOf(tab) + (action === 'r1' ? 1 : KEYS.length - 1)) % KEYS.length;
    return focusKey(`tab:${KEYS[to]}`);
  };
  const go = useCallback(name => { setTab(name); setTimeout(() => focusKey(`tab:${name}`), 20); }, []);
  const pick = (k, value) => {
    const why = onPick(k, value);
    if (why) show(why);
    return !why;
  };

  return (
    <FocusScope onAction={onAction}>
      <View className="w-screen h-screen">
        <TopBar tab={tab} inTabs={inTabs} onSelect={setTab} onEnter={() => focusKey(tab === 'stream' ? 'action' : 'content')}
          phase={engine.phase} liveSec={liveSec} language={settings.language} />
        <FocusScope focusKey="content" onBack={() => focusKey(`tab:${tab}`)}>
          <View className="absolute left-[64px] right-[64px] top-[112px] bottom-[64px]">
            <AnimatePresence mode="wait">
              <motion.View key={tab} className="absolute inset-0" variants={page} initial="hidden" animate="shown" exit="gone">
                <Screen engine={engine} settings={settings} onPick={pick} onGo={go} />
              </motion.View>
            </AnimatePresence>
          </View>
        </FocusScope>
        <View className="absolute right-[64px] bottom-[22px]">
          <Hints items={hints(inTabs, tab, engine.phase)} />
        </View>
        <Toast toast={toast} />
      </View>
    </FocusScope>
  );
}

function App() {
  const [phase, setPhase] = useState('splash');
  const [settings, setSettings] = useState(loadSettings);
  setLanguage(settings.language);  // before the screens below render their text
  const engine = useStreamEngine(settings);
  const done = useCallback(() => setPhase('main'), []);
  useEffect(() => { light('stream', false); }, []);

  // Returns why the value can't change (for a toast), or null once it is saved.
  const onPick = (k, value) => {
    if (lockedLive(k) && (engine.phase === 'live' || engine.phase === 'starting')) return 'Stop the stream first';
    if (settings[k] === value) return null;
    const updated = {...settings, [k]: value};
    setSettings(updated);
    saveSettings(updated);
    return null;
  };

  return (
    <View className={hasStage() ? 'w-screen h-screen' : 'w-screen h-screen bg-ink'}>
      <Backdrop />
      <FocusBridge />
      <HaloFollower />
      <AnimatePresence mode="wait">
        {phase === 'splash'
          ? <Splash key="splash" onDone={done} />
          : <Main key="main" engine={engine} settings={settings} onPick={onPick} />}
      </AnimatePresence>
    </View>
  );
}

AppRegistry.registerComponent('ps5-stream', () => App);
