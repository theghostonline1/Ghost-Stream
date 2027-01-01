// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Connect: how to watch, in three cards. The viewer's download as a QR code, the two lines that start
// it, and the OBS source with this console's address filled in.
import {View, Text, Image, motion} from '@ps5-react/core';

import {useHalo} from '../ui/stage.jsx';
import {rise} from '../../ui.jsx';
import {t} from '../../strings.js';
import qr from '../../assets/qr-viewer.png';
import {COLOR, ROSE, VIOLET, px} from '../theme.js';

function Card({focusKey, step, title, children}) {
  useHalo(focusKey, step === 3 ? VIOLET : ROSE, 24);
  return (
    <View focusable focusKey={focusKey} className="w-[365px] h-[330px] rounded-3xl bg-panel/75 border-2 border-white/10 focused:border-snow p-[26px] gap-[18px]">
      <View className="flex-row items-center gap-[14px]">
        <View className="w-[40px] h-[40px] rounded-full items-center justify-center"
          style={{backgroundGradient: {type: 'linear', angle: 135, stops: [{color: ROSE, offset: 0}, {color: VIOLET, offset: 1}]}}}>
          <Text className="font-display text-[20px] text-white">{String(step)}</Text>
        </View>
        <Text className="font-display text-[28px] text-snow">{t(title)}</Text>
      </View>
      {children}
    </View>
  );
}

function Code({lines}) {
  return (
    <View className="rounded-2xl bg-ink/80 border border-white/10 px-[16px] py-[12px] gap-[6px]">
      {lines.map(line => (
        <Text key={line} className="font-mid text-[14px]" style={{color: line.startsWith('#') ? COLOR.muted : '#ffd0dc'}}>{line}</Text>
      ))}
    </View>
  );
}

export function ConnectScreen({engine}) {
  const ip = engine.consoleIp || t('<console-ip>');
  const field = (label, value) => (
    <View className="gap-[4px]">
      <Text className="font-semi text-[12px] text-muted">{t(label)}</Text>
      <Text className="font-heavy text-[15px]" style={{color: '#ffd0dc'}}>{value}</Text>
    </View>
  );
  return (
    <View className="absolute inset-0 pt-[10px]">
      <motion.View variants={rise} className="flex-row gap-[28px]">
        <Card focusKey="connect:viewer" step={1} title="Get the viewer">
          <Image source={qr} style={{width: px(176), height: px(176)}} />
          <Text className="font-semi text-[14px] text-soft">{t('macOS 12 or later')}</Text>
        </Card>
        <Card focusKey="connect:run" step={2} title="Open it">
          <Text className="font-inter text-[15px] text-soft">{t('Unzip it, then in Terminal:')}</Text>
          <Code lines={['cd Ghost-Stream-Viewer', 'xattr -dr com.apple.quarantine .', './ps5stream-view']} />
        </Card>
        <Card focusKey="connect:obs" step={3} title="Or use OBS">
          <Text className="font-inter text-[15px] text-soft leading-[22px]">{t('Add a Media Source, untick Local File:')}</Text>
          <View className="rounded-2xl bg-ink/80 border border-white/10 px-[16px] py-[14px] gap-[12px]">
            {field('Input', `http://${ip}:9963/stream.ts`)}
            {field('Input format', 'mpegts')}
          </View>
        </Card>
      </motion.View>
    </View>
  );
}
