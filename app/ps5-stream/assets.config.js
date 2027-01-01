// Sizes are discovered from the classes. ACCENTS are the letters the translations in strings.js need.
const ACCENTS = 'ÀÁÂÃÇÉÊÍÓÔÕÚàáâãçéêíóôõú';
const SIGNS = '…·→←×—–‹›';
export default {fonts: {
  'Inter-Regular': {extraGlyphs: SIGNS + ACCENTS},
  'Inter-Medium': {extraGlyphs: SIGNS + ACCENTS},
  'Inter-SemiBold': {extraGlyphs: SIGNS + ACCENTS},
  'Inter-Bold': {extraGlyphs: SIGNS + ACCENTS},
  'Archivo-ExtraBold': {extraGlyphs: SIGNS + ACCENTS},
}};
