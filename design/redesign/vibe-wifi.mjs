/* HTML adapter for Vibe Mode 0.3 Wi-Fi, network details and native password entry.
 * Source geometry: vibe-mode-0.3-design/tools/build_design.py, wifi / entry_page.
 * Original icons are copied unchanged; connection operations remain in PORT.
 */
export const VIBE_KEYBOARD_LAYERS = Object.freeze({
  lower:['qwertyuiop','asdfghjkl','zxcvbnm'],
  upper:['QWERTYUIOP','ASDFGHJKL','ZXCVBNM'],
  numbers:['1234567890','@#$%&*-+=','!?.,:/;'],
  symbols:['1234567890','_\\|~^[]{}',"<>()'\"`"]
});

const assets = {
  help:'help-32-white',language:'globe-38-cream',back:'back-32-white',
  wifi:'wifi-38-cream',offline:'wifi_off-22-grey',refresh:'refresh-32-white',
  eye:'eye-32-white',eyeOff:'eye_off-32-white',lock:'lock-20-grey',
  right:'chevron-20-dim',strong:'signal_3-38-cream',good:'signal_2-38-cream',weak:'signal_1-38-cream'
};
export function vibeIcon(name) {
  return `<img class="icon vibe-icon" src="./vibe/icons/${assets[name]}.png" alt="" aria-hidden="true">`;
}

export function createVibeWifiUI({t,esc,button,icon}) {
  const header = (title,scan=false,scanning=false) => `<header class="device-header vibe-header">${button('back',vibeIcon('back'),'header-icon','',`aria-label="${t('back')}"`)}<h2>${esc(title)}</h2>${scan?button('scan',vibeIcon('refresh'),'header-icon','',`aria-label="${t('scan')}" ${scanning?'disabled':''}`):''}</header>`;
  const lead = name => `<span class="vibe-row-icon">${vibeIcon(name)}</span>`;

  function list(wifi,networks,{sharing=false}={}) {
    const current=networks.find(ap=>ap.name===wifi.ssid);
    const others=networks.filter(ap=>!wifi.saved||ap!==current);
    const detail=wifi.connected?t(sharing?'vibeHostAddress':'vibeConnectedAddress'):t(wifi.saved?'savedHint':'vibePickNetwork');
    const currentCard=wifi.saved&&current
      ?button('wifi-detail',`${lead(wifi.connected?'wifi':'offline')}<span class="vibe-row-copy"><span class="vibe-row-title">${esc(current.name)}</span><span class="vibe-row-sub ${wifi.connected?'is-connected':''}">${detail}</span></span>${vibeIcon('right')}`,'vibe-network-row vibe-current',current.id)
      :`<section class="vibe-network-row vibe-current">${lead('offline')}<span class="vibe-row-copy"><span class="vibe-row-title">${t('unplugged')}</span><span class="vibe-row-sub">${detail}</span></span></section>`;
    const rows=others.map(ap=>button('ap',`${lead(ap.signal)}<span class="vibe-row-copy"><span class="vibe-row-title">${esc(ap.name)}</span><span class="vibe-row-sub">${t(ap.secure?'secured':'openNetwork')} · ${t('signal'+ap.signal)}</span></span>${ap.secure?vibeIcon('lock'):''}${vibeIcon('right')}`,'vibe-network-row',ap.id,`aria-label="${esc(ap.name)} · ${t(ap.secure?'secured':'openNetwork')}"`)).join('');
    return `${header(t('wifi'),true,wifi.scanning)}<div class="vibe-wifi-body">${currentCard}<p class="vibe-network-section" aria-live="polite">${t(wifi.scanning?'scanning':wifi.connected?'vibeOtherNetworks':'vibeNetworks')}${wifi.scanning?'':` · ${others.length}`}</p><div class="vibe-network-list" role="group" aria-label="${t('vibeNetworks')}">${rows}</div><p class="vibe-wifi-footnote">${t('wifi2G')}</p></div>`;
  }

  function details(wifi,ap,{sharing=false}={}) {
    const joined=wifi.connected&&wifi.ssid===ap.name;
    const address=joined?t(sharing?'vibeHostIP':'vibeLocalIP'):t('wifiDisconnected');
    return `${header(ap.name)}<div class="vibe-detail-body"><dl class="vibe-info-card">${[['vibeSignal',t('signal'+ap.signal)],['vibeSecurity',ap.secure?'WPA2-Personal':t('openNetwork')],['vibeIP',address]].map(([key,value])=>`<div><dt>${t(key)}</dt><dd>${esc(value)}</dd></div>`).join('')}</dl><p class="vibe-detail-note">${t('vibeNetworkNote')}</p><div class="vibe-detail-actions">${button('forget',`${icon('trash')}${t('forget')}`,'secondary vibe-forget')}${!joined?button('reconnect',t('reconnect'),'primary'):''}</div></div>`;
  }

  function keyboard(wifi,valid) {
    const layer=wifi.layer,letters=layer==='lower'||layer==='upper';
    const rows=VIBE_KEYBOARD_LAYERS[layer];
    const disabled=wifi.status==='joining'?'disabled':'';
    let keys='';
    for(let r=0;r<3;r++) {
      const chars=[...rows[r]],start=r<2?(480-(chars.length*42+(chars.length-1)*5.6))/2:72;
      keys+=chars.map((ch,i)=>button('type',esc(ch),'vibe-key',ch,`style="left:${start+i*47.6}px;top:${4+r*59}px;width:42px" aria-label="${esc(ch)}" ${disabled}`)).join('');
    }
    keys+=button(letters?'shift':'layer',letters?icon('shift'):layer==='numbers'?'#+=':'123','vibe-key vibe-function',layer==='numbers'?'symbols':'numbers',`style="left:8px;top:122px;width:56px" aria-label="${letters?'Shift':layer==='numbers'?'More symbols':'Numbers'}" aria-pressed="${layer==='upper'}" ${disabled}`);
    keys+=button('erase',icon('erase'),'vibe-key vibe-function','',`style="left:416px;top:122px;width:56px" aria-label="Backspace" ${disabled}`);
    keys+=button('layer',letters?'123':'ABC','vibe-key vibe-function',letters?'numbers':'lower',`style="left:16px;top:181px;width:80px" ${disabled}`);
    keys+=button('type',t('space'),'vibe-key',' ',`style="left:104px;top:181px;width:272px" aria-label="${t('space')}" ${disabled}`);
    keys+=button('join',t('vibeGo'),`vibe-key vibe-go${valid?' is-ready':''}`,'',`style="left:384px;top:181px;width:80px" ${disabled||!valid?'disabled':''}`);
    return `<div class="vibe-keyboard${disabled?' is-joining':''}" aria-label="${t('vibeKeyboard')}">${keys}</div>`;
  }

  function password(wifi,message,valid) {
    const joining=wifi.status==='joining';
    return `${header(wifi.target.name)}<div class="vibe-password-body"><div class="vibe-password-field"><input data-password type="${wifi.visible?'text':'password'}" value="${esc(wifi.password)}" placeholder="${t('vibePassword')}" maxlength="64" inputmode="none" autocomplete="off" spellcheck="false" aria-label="${t('vibePassword')}" ${joining?'disabled':''}>${button('password-visibility',vibeIcon(wifi.visible?'eyeOff':'eye'),'','',`aria-label="${t(wifi.visible?'hidePassword':'showPassword')}" ${joining?'disabled':''}`)}</div><p class="ess-password-message vibe-password-note${wifi.error?' error':''}${joining?' is-joining':''}" role="status">${joining?'<span class="vibe-spinner" aria-hidden="true"></span>':''}<span>${joining?t('joining')+' '+esc(wifi.target.name):message}</span></p>${keyboard(wifi,valid)}</div>`;
  }
  return {list,details,password};
}
