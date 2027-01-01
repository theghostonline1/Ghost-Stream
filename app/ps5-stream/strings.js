// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 HS
// The interface's text, in the language picked in Settings or the console's. The English text is the key, so anything without a
// translation shows in English. To add a language, add a table to LANGUAGES and its choice to settings.js.
import {DeviceInfo} from '@ps5-react/core';

const PT = {
  // tabs, state and hints
  'Stream': 'Transmitir', 'Settings': 'Ajustes', 'Stats': 'Dados', 'Connect': 'Conectar',
  'LIVE': 'AO VIVO', 'STARTING': 'INICIANDO', 'READY': 'PRONTO', 'WAITING': 'AGUARDANDO',
  'Switch': 'Trocar', 'Open': 'Abrir', 'Start': 'Iniciar', 'Stop': 'Parar', 'Back': 'Voltar', 'Select': 'Selecionar',

  // Stream
  'Starting the engine': 'Iniciando o engine', 'Live': 'Ao vivo', 'Starting': 'Iniciando',
  'Viewer connected': 'Visualizador conectado', 'OBS connected': 'OBS conectado', 'No viewer yet': 'Nenhum visualizador',
  'This PS5': 'Este PS5', 'Mac viewer': 'Visualizador do Mac',
  'Watching': 'Assistindo', 'Not open': 'Fechado', 'Receiving': 'Recebendo', 'Connected': 'Conectado', 'Not added': 'Não adicionado',
  'Start streaming': 'Transmitir', 'Stop streaming': 'Parar transmissão',
  'game audio': 'áudio do jogo', 'test pattern': 'imagem de teste', 'OBS media source': 'Fonte de mídia do OBS',
  '<console-ip>': '<ip-do-ps5>',

  // Settings
  'Resolution': 'Resolução', 'Frame rate': 'Quadros/s', 'Source': 'Fonte', 'Viewer': 'Visualizador',
  'The screen': 'A tela', 'Test pattern': 'Teste', 'First to connect': 'O primeiro', 'Last used': 'O último usado',
  'Needs a 4K TV output. On a smaller output it streams 1080p.': 'Precisa de saída 4K na TV. Com uma saída menor, transmite em 1080p.',
  'Half the data of 60 fps.': 'Metade dos dados de 60 fps.',
  'About half the bitrate of H.264 for the same picture.': 'Cerca de metade do bitrate do H.264 com a mesma imagem.',
  'For older software that can\'t play HEVC.': 'Para programas antigos que não abrem HEVC.',
  'The most the encoder takes. Use a cable.': 'O máximo que o codificador aceita. Use cabo de rede.',
  'The TV picture and the game audio, on the console\'s video encoder.': 'A imagem da TV e o áudio do jogo, no codificador de vídeo do console.',
  'A moving test picture encoded on the CPU, no audio.': 'Uma imagem de teste em movimento, codificada na CPU, sem áudio.',
  'The first Mac to connect gets the stream.': 'O primeiro Mac a conectar recebe a transmissão.',
  'The Mac used last time gets it back.': 'O último Mac usado recebe a transmissão de novo.',
  'Language': 'Idioma', 'Automatic': 'Automático',
  'The console\'s language, or English if the app isn\'t translated to it.': 'O idioma do console, ou inglês se o app não tiver tradução para ele.',
  'Wired': 'Cabo', 'Tight': 'No limite',
  'Stop the stream to change settings': 'Pare a transmissão para mudar os ajustes',
  'Stop the stream first': 'Pare a transmissão primeiro',

  // Stats
  'Latency': 'Latência', 'Capture and encode': 'Captura e codificação', 'Network': 'Rede', 'Decode and show': 'Decodificação e exibição',
  'Of wired gigabit': 'Da rede gigabit', 'Round trip': 'Ida e volta', 'Lost packets': 'Pacotes perdidos',
  'Dropped frames': 'Quadros descartados', 'Frames sent': 'Quadros enviados',

  // Connect
  'Get the viewer': 'Baixe o app', 'macOS 12 or later': 'macOS 12 ou mais recente',
  'Open it': 'Abra', 'Unzip it, then in Terminal:': 'Descompacte e, no Terminal:',
  'Or use OBS': 'Ou use o OBS', 'Add a Media Source, untick Local File:': 'Adicione uma Fonte de mídia e desmarque Arquivo local:',
  'Input': 'Entrada', 'Input format': 'Formato de entrada',

  // what the engine says (engine.c)
  'Could not start': 'Não foi possível iniciar',
  'Could not start the stream thread': 'Não foi possível iniciar a transmissão',
  'Viewer disconnected': 'Visualizador desconectado', 'OBS disconnected': 'OBS desconectado',
  'PS VR2 is in use: streaming the TV picture': 'PS VR2 em uso: transmitindo a imagem da TV',
  'PS VR2 is off: streaming the screen': 'PS VR2 desligado: transmitindo a tela',
  'The console\'s capture service didn\'t load': 'O serviço de captura do console não carregou',
  'Out of memory': 'Memória insuficiente',
  'The test pattern is H.264': 'A imagem de teste usa H.264',
  'Open ps5stream-view on your Mac or add the OBS source first': 'Primeiro abra o ps5stream-view no Mac ou adicione a fonte no OBS',
};

// Engine messages with values in them: [pattern, translation].
const PT_PATTERNS = [
  [/^Encoder keeps (\d+) of (\d+) fps at this size$/, 'O codificador faz $1 de $2 fps nesta resolução'],
  [/^The console's output is under (\d+)p, streaming 1080p$/, 'A saída do console é menor que $1p, transmitindo em 1080p'],
  [/^Out of memory for (\d+x\d+)$/, 'Memória insuficiente para $1'],
  [/^Capture is busy \(Remote Play or another streaming app\?\)( with PS VR2 in use)? \((.+)\)$/, (_, vr, code) => `Captura ocupada (Remote Play ou outro app de transmissão?)${vr ? ' com o PS VR2 em uso' : ''} (${code})`],
  [/^Capture didn't start at (.+?)( with PS VR2 in use)? \((.+)\)$/, (_, step, vr, code) => `A captura não iniciou em ${step}${vr ? ' com o PS VR2 em uso' : ''} (${code})`],
];

const LANGUAGES = {en: {text: {}, patterns: []}, pt: {text: PT, patterns: PT_PATTERNS}};

function systemLanguage() {
  try {
    return String(DeviceInfo.get().language || '').slice(0, 2).toLowerCase();
  } catch (err) {
    return 'en';
  }
}

let language = LANGUAGES.en;

/** Sets what t() answers in: a key of LANGUAGES, or 'auto' for the console's language. */
export function setLanguage(choice) {
  language = LANGUAGES[choice === 'auto' ? systemLanguage() : choice] || LANGUAGES.en;
}

/** The text in the current language, or as given when it has no translation. */
export function t(text) {
  if (language.text[text]) return language.text[text];
  const hit = language.patterns.find(([pattern]) => pattern.test(text));
  return hit ? text.replace(hit[0], hit[1]) : text;
}
