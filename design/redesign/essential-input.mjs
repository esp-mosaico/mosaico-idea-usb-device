/* Local input preferences only. Never store connection state or credentials. */
export const INPUT_PREFERENCE_KEY = 'port.essential.input.v1';
export const DEFAULT_SHORTCUTS = Object.freeze(['copy','paste','undoKey','volDown','volUp','muteKey','play','capture','lock']);
export const SHORTCUT_GROUPS = Object.freeze({
  office: Object.freeze(['copy','paste','cut','undoKey','redo','selectAll','save','find','switchApp']),
  media: Object.freeze(['volDown','volUp','muteKey','play']),
  system: Object.freeze(['capture','lock','enterKey','escapeKey','backspace'])
});
export const SHORTCUT_ACTIONS = Object.freeze(Object.values(SHORTCUT_GROUPS).flat());
const allowed = new Set(SHORTCUT_ACTIONS);
const validKeys = keys => Array.isArray(keys) && keys.length === 9 && new Set(keys).size === 9 && keys.every(key => allowed.has(key));

export function normalizeInputPreferences(value) {
  const data = value && value.version === 1 ? value : {};
  return {
    version: 1,
    shortcutOS: ['mac','win'].includes(data.shortcutOS) ? data.shortcutOS : 'mac',
    inputTab: ['pad','keys'].includes(data.inputTab) ? data.inputTab : 'pad',
    keys: validKeys(data.keys) ? [...data.keys] : [...DEFAULT_SHORTCUTS]
  };
}

export function loadInputPreferences(storage) {
  let raw;
  try { raw = storage.getItem(INPUT_PREFERENCE_KEY); }
  catch { return {preferences:normalizeInputPreferences(null), available:false}; }
  let data;
  try { data = raw ? JSON.parse(raw) : null; } catch { data = null; }
  return {preferences:normalizeInputPreferences(data), available:true};
}

export function storeInputPreferences(value, storage) {
  const preferences = normalizeInputPreferences(value);
  try {
    storage.setItem(INPUT_PREFERENCE_KEY, JSON.stringify(preferences));
    return {preferences, available:true};
  } catch { return {preferences, available:false}; }
}

export function selectShortcut(keys, slot, action) {
  const result = validKeys(keys) ? [...keys] : [...DEFAULT_SHORTCUTS];
  if (!Number.isInteger(slot) || slot < 0 || slot > 8 || !allowed.has(action)) return result;
  const existing = result.indexOf(action);
  if (existing >= 0) [result[slot], result[existing]] = [result[existing], result[slot]];
  else result[slot] = action;
  return result;
}

export function moveShortcut(keys, from, to) {
  const result = validKeys(keys) ? [...keys] : [...DEFAULT_SHORTCUTS];
  if (![from,to].every(index => Number.isInteger(index) && index >= 0 && index <= 8)) return result;
  result.splice(to, 0, result.splice(from, 1)[0]);
  return result;
}
