/* Complete A-direction prototype. Every connection and picture is simulated. */
import {DEFAULT_SHORTCUTS, SHORTCUT_GROUPS, SHORTCUT_ACTIONS, loadInputPreferences, storeInputPreferences, selectShortcut, moveShortcut} from './essential-input.mjs';
import {HELP_TOPICS} from './essential-help.mjs';
import {createVibeWifiUI, vibeIcon, VIBE_KEYBOARD_LAYERS} from './vibe-wifi.mjs';
const copy = {
  zh: {
    vibePickNetwork:'请选择下方网络',vibeOtherNetworks:'其他网络',vibeNetworks:'可用网络',vibeConnectedAddress:'已连接 · 192.168.1.100',vibeHostAddress:'已连接 · IP 由电脑获取',vibeHostIP:'由电脑获取',vibeLocalIP:'192.168.1.100',vibeSignal:'信号',vibeSecurity:'安全性',vibeIP:'IP 地址',vibeNetworkNote:'忘记后，再次连接需输入密码。',signalstrong:'强',signalgood:'良好',signalweak:'弱',vibePassword:'输入密码',vibeKeyboard:'密码键盘',vibeGo:'连接',
    editKeys:'编辑按键',editShortcuts:'编辑快捷键',editHint:'点按替换 · 拖动排序',chooseKey:'选择快捷键',swapHint:'已在面板中的按键会交换位置',office:'办公',media:'媒体',system:'系统',saveKeys:'保存',defaults:'恢复默认',keysApplied:'本次已应用',keysAppliedOffline:'本次生效 · 未接电脑',keysSaved:'已保存',keysSavedOffline:'已保存 · 未接电脑',orderChanged:'顺序已调整',discardTitle:'放弃此次修改？',discardBody:'保存前的按键与顺序会保留。',discard:'放弃',storageUnavailable:'键鼠偏好未能写入浏览器；本次修改仅在当前页面有效。',cut:'剪切',redo:'重做',selectAll:'全选',save:'保存',find:'查找',switchApp:'切换应用',enterKey:'回车',escapeKey:'退出',backspace:'退格',helpAndDevice:'帮助与设备',troubleshoot:'问题排查',symptomUsb:'USB 不识别',symptomDisplay:'扩展屏没画面',symptomCamera:'摄像头异常',symptomAudio:'声音异常',symptomInput:'键鼠没反应',symptomNetwork:'网络上不了',stepOf:'第 {step} / 3 步',nextStep:'下一步',resolved:'已解决',stillBlocked:'仍未解决',checksDone:'检查后仍未恢复？',manualHelp:'请以设备和电脑端的实际反馈为准。',otherIssues:'其他问题',returnUse:'返回',restartChecks:'重新排查',goDevice:'设备信息',goWifi:'选择 Wi-Fi',goControls:'打开控制',chooseLayout:'选择布局',usbHelp:'USB 连接排查',needMode:'先启用{mode}',modePrerequisite:'当前是{mode}。切换 USB 功能后，电脑会重新识别设备。',resumeHelp:'USB 功能已暂停，请恢复后重试。',trafficDetails:'流量信息',trafficNote:'当前流量不代表外网一定可达。',traffic:'当前流量',inputEditPosition:'按键 {position} · {key}',
    pauseUsb:'暂停',audioHostFeed:'音频使用',audioBoth:'播放和收音',audioOutput:'仅播放',audioInput:'仅收音',audioNone:'未使用',microphoneMuted:'麦克风已静音',wifi2G:'仅显示 2.4 GHz 网络',audioAndMic:'播放与收音中',previewOffline:'本机预览 · 未接电脑',savedHint:'已保存的网络可直接重连',openControls:'进入控制',resumeUsb:'启用 USB',ready:'准备就绪',connectToUse:'连接电脑后使用',usbPaused:'USB 功能已暂停',pictureLive:'画面显示中',speakerMuted:'扬声器已静音',micLive:'正在收音',notInUse:'未在使用',previewOnly:'本机预览',cameraHostFeed:'电脑取流',feedReal:'实拍',feedSign:'信号牌',feedBoth:'两路同时',feedNone:'未取流',previewSign:'预览信号牌',cameraSignHint:'ESP-Mosaico Sign · 仅 Windows / Linux',shortcutLayout:'快捷键布局',layoutNote:'仅影响键鼠快捷键。',reconnect:'重新连接',savedNetwork:'已保存',networkInfo:'网络信息',savedPasswordExpired:'密码已更改，请重新输入',retry:'重试',chooseAnother:'选择 Wi-Fi',joinFailed:'未能连接',networkMissingBody:'未找到该网络。靠近路由器后重试，或选择其他网络。',connectionLost:'连接已断开',guidePlatform:'电脑系统',unmuteMic:'取消麦克风静音',muteMic:'静音麦克风',unmuteSpeaker:'取消扬声器静音',muteSpeaker:'静音扬声器',
    signPlatform:'需 Windows / Linux',
    disconnect:'断开',
    edition:'极简仪器 · 使用流程优化',heading:'一根线，<br>各就各位。',resolutionNote:'原生设备画面',simulation:'模拟状态',computer:'电脑',active:'已连接 · 使用中',idle:'已连接 · 空闲',unplugged:'未连接',picture:'画面',waitingFeed:'等待',liveFeed:'显示中',permissionFeed:'需要授权',driverFeed:'需要驱动',cameraModule:'摄像头模块',modulePresent:'已插入',moduleMissing:'未插入',wifiConnected:'已连接',wifiNone:'尚未配置',wifiLost:'连接中断',reset:'重置模拟',backKey:'返回',keyHint:'键盘 A 返回 · Esc 关闭弹层',prototypeNote:'可交互原型 · 所有画面与连接均为模拟，不会操作真实设备。键鼠偏好会在此浏览器保留。',joinDemo:'连接结果演示',nextJoin:'下次连接',joinSuccess:'成功',joinWrongPassword:'密码错误',joinNotFound:'找不到网络',
    home:'首页',display:'扩展屏',audio:'声卡',camera:'摄像头',input:'键鼠',network:'网卡',settings:'设置',back:'返回',info:'使用说明',connected:'已连接',noComputer:'未连接电脑',usbDetached:'USB 已暂停',current:'当前模式',switchMode:'切换功能',open:'打开',enable:'启用',cancel:'取消',done:'完成',switch:'切换',switching:'正在切换到{mode}',reconnecting:'电脑正在重新识别',switchTitle:'切换到{mode}？',switchBody:'会停止当前 USB 功能，电脑约 1 秒后重新连接。返回首页不会停止当前功能。',busy:'{mode}正在使用',
    displayWaiting:'等待电脑画面',displayWaitingBody:'在电脑上打开显示程序，画面会自动出现。',displayUnpluggedBody:'请用 USB 数据线连接电脑。',displayPermission:'需要电脑授权',displayPermissionBody:'请在电脑的隐私设置中允许录屏。',displayDriver:'需要显示驱动',displayDriverBody:'请先在 Windows 上安装显示驱动。',macHint:'Mac：打开 PORT Display',winHint:'Windows：先安装显示驱动',connectionGuide:'连接说明',macStep1:'在电脑上打开 PORT Display。',macStep2:'允许录屏；需要触摸控制时，再允许辅助功能。',winStep1:'安装乐鑫 IDD 显示驱动。',winStep2:'在电脑显示设置中启用 ESP-Mosaico Display。',displayStep3:'接入 USB-C 数据线。',displayBackHint:'按 AI 键返回',desktopTitle:'工作空间',desktopDay:'今天',desktopHeadline:'给专注，\n多一点空间。',desktopTask1:'完成手上的一件事',desktopTask2:'留出思考的时间',
    playing:'正在播放',audioIdle:'等待电脑播放',connectComputer:'请用 USB 连接电脑',computerVolume:'电脑音量',followsComputer:'跟随电脑',mic:'麦克风',speaker:'扬声器',muted:'已静音',on:'已开启',soundOn:'声音开启',audioDetails:'音频详情',sampleRate:'采样率',bitDepth:'位深',output:'扬声器',mono:'单声道输出',audioDetailsBody:'音量由电脑控制，静音只作用于 PORT。',
    cameraReal:'实拍',cameraSign:'信号牌',cameraInUse:'电脑使用中',cameraWaiting:'等待电脑调用',cameraWaitingBody:'在电脑的相机应用中选择 ESP-Mosaico Camera。',cameraMissing:'未检测到摄像头',cameraMissingBody:'请检查左侧摄像头模块。',cameraRealHint:'电脑选择 ESP-Mosaico Camera',clock:'时钟',onAir:'直播牌',away:'暂离牌',draw:'手写',brb:'马上回来',cameraHelp:'摄像头说明',cameraHelp1:'电脑端：实拍选择 ESP-Mosaico Camera，信号牌选择 ESP-Mosaico Sign。',cameraHelp2:'信号牌是独立的第二路摄像头。',cameraHelpMac:'macOS 仅能使用实拍；Windows 和 Linux 可使用两路。',cameraHelpSelection:'这里仅切换本机预览，电脑端决定取流来源。',clear:'清空',ink:'颜色',undo:'撤销',clearTitle:'清空手写画面？',clearBody:'当前画面会被清空，不能撤销。',
    sharing:'正在共享',waitingNetwork:'等待电脑联网',wifiDisconnected:'Wi-Fi 已断开',wifiNotSet:'先连接 Wi-Fi',wifiNotSetBody:'连上无线网络后，就能分享给电脑。',chooseWifi:'选择 Wi-Fi',download:'下载',upload:'上传',networkNotice:'共享时，Wi-Fi 远程管理暂停。',networkWaitingNotice:'电脑启用 ESP-Mosaico Network 后，即可上网。',networkOfflineNotice:'用 USB 连接电脑后，即可分享网络。',networkLostNotice:'重新连接 Wi-Fi 后，会自动恢复共享。',networkHelp:'网卡说明',networkHelp1:'把设备的 Wi-Fi 通过 USB 分享给电脑。',networkHelp2:'共享期间，Wi-Fi 远程管理会暂停。',networkHelp3:'切换模式或拔掉电脑后，远程管理恢复。',
    wifi:'Wi-Fi',language:'语言',languageName:'简体中文',brightness:'亮度',deviceMaintenance:'设备与维护',deviceId:'设备',firmware:'固件',deviceAddress:'设备地址',addressShared:'共享时停用',usbOff:'暂停 USB',usbOn:'恢复 USB',usbOffTitle:'暂停 USB 功能？',usbOffBody:'电脑会断开当前的{mode}，随后可在这里恢复。',vibeTitle:'进入 Vibe Mode？',vibeBody:'USB 功能会停止，用于设备维护与更新。',enter:'进入',maintenanceBody:'设备维护与更新',maintenanceHint:'PORT 的 USB 功能已暂停。',restartPort:'重启回 PORT',
    scanning:'正在搜索网络',scan:'重新搜索',joinWifi:'加入 Wi-Fi',notJoined:'选择一个网络',secured:'需要密码',openNetwork:'开放网络',join:'连接',joining:'正在连接',joiningHint:'按返回可取消',passwordHint:'密码 · 至少 8 个字符',passwordShort:'密码至少 8 位',wrongPassword:'密码不对，请重试',networkNotFound:'找不到网络，请重试',showPassword:'显示密码',hidePassword:'隐藏密码',space:'空格',forget:'忘记此网络',forgetTitle:'忘记这个网络？',forgetBody:'会断开 Wi-Fi 并清除已保存的网络。仍可在这里重新连接。',forgetConfirm:'忘记',connection:'连接状态',
    trackpad:'触控板',shortcuts:'快捷键',leftClick:'左键',rightClick:'右键',padLine1:'单指移动，轻点单击',padLine2:'双指滚动，轻点为右键',padReady:'触控即移动',keysReady:'按下即发送',sent:'已发送',clicked:'已单击',moved:'正在移动',scrolled:'已滚动',rightSent:'已单击右键',leftSent:'已单击左键',copy:'复制',paste:'粘贴',undoKey:'撤销',volDown:'音量 −',volUp:'音量 +',muteKey:'静音',play:'播放',capture:'截图',lock:'锁屏',switchOS:'切换 Mac / Windows 快捷键'
  },
  en: {
    vibePickNetwork:'Pick a network below',vibeOtherNetworks:'OTHER NETWORKS',vibeNetworks:'NETWORKS',vibeConnectedAddress:'Connected · 192.168.1.100',vibeHostAddress:'Connected · IP on computer',vibeHostIP:'Assigned to computer',vibeLocalIP:'192.168.1.100',vibeSignal:'Signal',vibeSecurity:'Security',vibeIP:'IP address',vibeNetworkNote:'Enter the password again after forgetting.',signalstrong:'Strong',signalgood:'Good',signalweak:'Weak',vibePassword:'Type the password',vibeKeyboard:'Password keyboard',vibeGo:'GO',
    editKeys:'Edit keys',editShortcuts:'Edit shortcuts',editHint:'Tap to replace · Drag to reorder',chooseKey:'Choose a shortcut',swapHint:'An existing key swaps with this slot',office:'Office',media:'Media',system:'System',saveKeys:'Save',defaults:'Reset keys',keysApplied:'Applied for now',keysAppliedOffline:'Applied · No computer',keysSaved:'Saved',keysSavedOffline:'Saved · No computer',orderChanged:'Order changed',discardTitle:'Discard these edits?',discardBody:'Your previously saved keys and order will remain.',discard:'Discard',storageUnavailable:'Input preferences could not be saved in this browser. These changes last only in this page.',cut:'Cut',redo:'Redo',selectAll:'Select all',save:'Save',find:'Find',switchApp:'Switch app',enterKey:'Enter',escapeKey:'Escape',backspace:'Backspace',helpAndDevice:'Help & device',troubleshoot:'Troubleshooting',symptomUsb:'USB not found',symptomDisplay:'No picture',symptomCamera:'Camera issues',symptomAudio:'No audio',symptomInput:'No input',symptomNetwork:'No network',stepOf:'Step {step} / 3',nextStep:'Next',resolved:'Resolved',stillBlocked:'Still blocked',checksDone:'Still not working?',manualHelp:'Confirm the result on your computer.',otherIssues:'Other issues',returnUse:'Go back',restartChecks:'Start again',goDevice:'Device info',goWifi:'Choose Wi-Fi',goControls:'Open controls',chooseLayout:'Choose layout',usbHelp:'USB troubleshooting',needMode:'Enable {mode} first',modePrerequisite:'Currently using {mode}. Switching USB functions reconnects your computer.',resumeHelp:'USB is paused. Resume it, then try again.',trafficDetails:'Traffic details',trafficNote:'Current traffic does not confirm internet access.',traffic:'Current traffic',inputEditPosition:'Key {position} · {key}',
    pauseUsb:'Pause',audioHostFeed:'Audio use',audioBoth:'Playback and mic',audioOutput:'Playback only',audioInput:'Mic only',audioNone:'Not in use',microphoneMuted:'Mic muted',wifi2G:'2.4 GHz networks only',audioAndMic:'Audio & mic in use',previewOffline:'Preview · No computer',savedHint:'Tap saved Wi-Fi to reconnect',openControls:'Open controls',resumeUsb:'Enable USB',ready:'Ready',connectToUse:'Connect to use',usbPaused:'USB is paused',pictureLive:'Picture is live',speakerMuted:'Speaker muted',micLive:'Mic live',notInUse:'Not in use',previewOnly:'Preview on PORT',cameraHostFeed:'Host feed',feedReal:'Camera',feedSign:'Sign',feedBoth:'Both feeds',feedNone:'No feed',previewSign:'Preview sign',cameraSignHint:'ESP-Mosaico Sign · Windows / Linux only',shortcutLayout:'Shortcut layout',layoutNote:'Only changes input shortcuts.',reconnect:'Reconnect',savedNetwork:'Saved',networkInfo:'Network details',savedPasswordExpired:'Password changed. Enter it again.',retry:'Retry',chooseAnother:'Choose Wi-Fi',joinFailed:'Could not connect',networkMissingBody:'Network not found. Move closer and retry, or choose another network.',connectionLost:'Disconnected',guidePlatform:'Computer system',unmuteMic:'Unmute microphone',muteMic:'Mute microphone',unmuteSpeaker:'Unmute speaker',muteSpeaker:'Mute speaker',
    signPlatform:'Windows / Linux only',
    disconnect:'Disconnect',
    edition:'Essential · Usability review',heading:'One port.<br>Everything in place.',resolutionNote:'NATIVE DEVICE SURFACE',simulation:'SIMULATION',computer:'Computer',active:'Connected · Active',idle:'Connected · Idle',unplugged:'Not connected',picture:'Picture',waitingFeed:'Waiting',liveFeed:'Live',permissionFeed:'Permission needed',driverFeed:'Driver needed',cameraModule:'Camera module',modulePresent:'Present',moduleMissing:'Missing',wifiConnected:'Connected',wifiNone:'Not configured',wifiLost:'Disconnected',reset:'Reset simulation',backKey:'Back',keyHint:'A = AI back · Esc = close dialog',prototypeNote:'Interactive prototype · All pictures and connections are simulated. No real device is controlled. Input preferences are kept in this browser.',joinDemo:'Simulate a join result',nextJoin:'Next connection',joinSuccess:'Success',joinWrongPassword:'Wrong password',joinNotFound:'Network not found',
    home:'Home',display:'Display',audio:'Audio',camera:'Camera',input:'Input',network:'Network',settings:'Settings',back:'Back',info:'Help',connected:'Connected',noComputer:'No computer',usbDetached:'USB paused',current:'CURRENT MODE',switchMode:'Switch mode',open:'Open',enable:'Enable',cancel:'Cancel',done:'Done',switch:'Switch',switching:'Switching to {mode}',reconnecting:'Your computer is reconnecting',switchTitle:'Switch to {mode}?',switchBody:'Stops the current USB function. The computer reconnects in about 1 second. Going Home keeps the current function running.',busy:'{mode} is in use',
    displayWaiting:'Waiting for a picture',displayWaitingBody:'Open the display app on your computer. Its picture appears automatically.',displayUnpluggedBody:'Connect your computer with a USB data cable.',displayPermission:'Permission needed',displayPermissionBody:'Allow screen recording in your computer’s privacy settings.',displayDriver:'Display driver needed',displayDriverBody:'Install the Windows display driver first.',macHint:'Mac: open PORT Display',winHint:'Windows: install the display driver',connectionGuide:'Connection guide',macStep1:'Open PORT Display on your Mac.',macStep2:'Allow screen recording. Allow Accessibility for touch control.',winStep1:'Install the Espressif IDD driver.',winStep2:'Enable ESP-Mosaico Display in display settings.',displayStep3:'Connect a USB-C data cable.',displayBackHint:'Press AI to go back',desktopTitle:'Workspace',desktopDay:'TODAY',desktopHeadline:'Make room\nfor focus.',desktopTask1:'Finish one thing at a time',desktopTask2:'Leave space to think',
    playing:'Playing audio',audioIdle:'Waiting for audio',connectComputer:'Connect a computer with USB',computerVolume:'Host volume',followsComputer:'Set on computer',mic:'Mic',speaker:'Speaker',muted:'Muted',on:'On',soundOn:'Sound on',audioDetails:'Audio details',sampleRate:'Sample rate',bitDepth:'Bit depth',output:'Speaker',mono:'Mono output',audioDetailsBody:'Volume follows your computer. Mute affects PORT only.',
    cameraReal:'Camera',cameraSign:'Sign',cameraInUse:'In use by computer',cameraWaiting:'Waiting for an app',cameraWaitingBody:'Select ESP-Mosaico Camera in your camera app.',cameraMissing:'No camera module',cameraMissingBody:'Check the camera module in the left slot.',cameraRealHint:'Select ESP-Mosaico Camera',clock:'Clock',onAir:'On air',away:'Away',draw:'Draw',brb:'BE RIGHT BACK',cameraHelp:'Camera guide',cameraHelp1:'On your computer: ESP-Mosaico Camera for the module; ESP-Mosaico Sign for the sign.',cameraHelp2:'The sign is a separate second camera.',cameraHelpMac:'macOS: live camera only. Windows / Linux: both feeds.',cameraHelpSelection:'These tabs change the local preview. Your computer chooses its feed.',clear:'Clear',ink:'Ink',undo:'Undo',clearTitle:'Clear this drawing?',clearBody:'The current picture will be erased. This cannot be undone.',
    sharing:'Sharing connection',waitingNetwork:'Waiting for your computer',wifiDisconnected:'Wi-Fi disconnected',wifiNotSet:'Connect Wi-Fi first',wifiNotSetBody:'Join a wireless network to share it with your computer.',chooseWifi:'Choose Wi-Fi',download:'Download',upload:'Upload',networkNotice:'Remote management pauses while sharing.',networkWaitingNotice:'Enable ESP-Mosaico Network on your computer.',networkOfflineNotice:'Connect a computer with USB to share Wi-Fi.',networkLostNotice:'Sharing resumes when Wi-Fi reconnects.',networkHelp:'Network guide',networkHelp1:'Share Wi-Fi with your computer over USB.',networkHelp2:'Remote management over Wi-Fi pauses while sharing.',networkHelp3:'Unplug or switch modes to restore it.',
    wifi:'Wi-Fi',language:'Language',languageName:'English',brightness:'Brightness',deviceMaintenance:'Device & maintenance',deviceId:'Device',firmware:'Firmware',deviceAddress:'Device address',addressShared:'Paused while sharing',usbOff:'Pause USB',usbOn:'Resume USB',usbOffTitle:'Pause USB?',usbOffBody:'Your computer will lose {mode}. You can resume USB here.',vibeTitle:'Enter Vibe Mode?',vibeBody:'USB functions will stop for device maintenance and updates.',enter:'Enter',maintenanceBody:'Device maintenance & updates',maintenanceHint:'PORT USB functions are paused.',restartPort:'Restart into PORT',
    scanning:'Searching for networks',scan:'Scan again',joinWifi:'Join Wi-Fi',notJoined:'Choose a network',secured:'Password protected',openNetwork:'Open network',join:'Join',joining:'Connecting',joiningHint:'Go back to cancel',passwordHint:'Password · 8 or more characters',passwordShort:'Use at least 8 characters',wrongPassword:'Wrong password. Try again.',networkNotFound:'Network not found. Try again.',showPassword:'Show password',hidePassword:'Hide password',space:'Space',forget:'Forget network',forgetTitle:'Forget this network?',forgetBody:'Disconnect Wi-Fi and forget this saved network. You can choose a new one here.',forgetConfirm:'Forget',connection:'Connection',
    trackpad:'Trackpad',shortcuts:'Shortcuts',leftClick:'Left click',rightClick:'Right click',padLine1:'One finger moves. Tap to click.',padLine2:'Two fingers scroll or tap to right-click.',padReady:'Touch to move',keysReady:'Tap a key to send',sent:'Sent',clicked:'Clicked',moved:'Moving pointer',scrolled:'Scrolled',rightSent:'Right click sent',leftSent:'Left click sent',copy:'Copy',paste:'Paste',undoKey:'Undo',volDown:'Vol −',volUp:'Vol +',muteKey:'Mute',play:'Play',capture:'Capture',lock:'Lock',switchOS:'Switch Mac / Windows shortcuts'
  }
};

const paths = {
  grip:'<circle cx="11" cy="7" r="1"/><circle cx="21" cy="7" r="1"/><circle cx="11" cy="16" r="1"/><circle cx="21" cy="16" r="1"/><circle cx="11" cy="25" r="1"/><circle cx="21" cy="25" r="1"/>',
  cut:'<circle cx="7" cy="24" r="4"/><circle cx="7" cy="8" r="4"/><path d="m10 11 17 17M10 21 27 4"/>',
  redo:'<path d="M27 7v10H17m10 0a11 11 0 1 0-4 10"/>',
  selectAll:'<rect x="4" y="4" width="24" height="24" rx="3" stroke-dasharray="3 4"/><path d="m10 16 4 4 9-9"/>',
  save:'<path d="M4 4h20l4 4v20H4zM10 4v9h12V4M10 28V18h12v10"/>',
  find:'<circle cx="13" cy="13" r="9"/><path d="m20 20 9 9"/>',
  switchApp:'<rect x="3" y="4" width="20" height="19" rx="3"/><path d="M10 26v3h19V12h-3M8 10h10"/>',
  enterKey:'<path d="M27 5v12H5m7-7-7 7 7 7"/>',
  escapeKey:'<path d="M19 4h9v24h-9M22 16H3m7-7-7 7 7 7"/>',
  down:'<path d="m7 12 9 9 9-9"/>',
  usb:'<path d="M16 28V4m-5 5 5-5 5 5M16 20l-8-6V9M16 16l8-5V7"/><circle cx="8" cy="7" r="2"/><rect x="22" y="3" width="4" height="4" rx=".5"/><circle cx="16" cy="28" r="2"/>',
  sun:'<circle cx="16" cy="16" r="5"/><path d="M16 2v4m0 20v4M2 16h4m20 0h4M6 6l3 3m14 14 3 3M6 26l3-3M23 9l3-3"/>',
  clock:'<circle cx="16" cy="16" r="12"/><path d="M16 8v9l6 3"/>',
  air:'<rect x="7" y="9" width="18" height="14" rx="3"/><circle cx="16" cy="16" r="3"/><path d="M3 10v12M29 10v12"/>',
  away:'<path d="M8 29V4h16v25M13 4v25M20 17h1M4 29h24"/>',
  pen:'<path d="m6 22-2 7 7-2L28 10l-5-5zM19 9l5 5M6 22l5 5"/>',
  trash:'<path d="M4 8h24M11 8V4h10v4M7 8l2 21h14l2-21M13 13v10M19 13v10"/>',
  download:'<path d="M16 3v19m-7-7 7 7 7-7M5 24v5h22v-5"/>',
  upload:'<path d="M16 23V4m-7 7 7-7 7 7M5 24v5h22v-5"/>',
  leftMouse:'<rect x="6" y="2" width="20" height="28" rx="10"/><path d="M16 2v13H6M16 15h10"/><path d="M10 7v4" stroke-width="3"/>',
  rightMouse:'<rect x="6" y="2" width="20" height="28" rx="10"/><path d="M16 2v13H6M16 15h10"/><path d="M22 7v4" stroke-width="3"/>',
  home:'<path d="m3 15 13-11 13 11M7 12v17h18V12M13 29V18h6v11"/>',
  display:'<rect x="3" y="4" width="26" height="18" rx="2"/><path d="M11 28h10M16 22v6"/>',
  audio:'<path d="M4 13v6M10 8v16M16 3v26M22 8v16M28 12v8"/>',
  camera:'<rect x="3" y="8" width="26" height="20" rx="4"/><path d="m10 8 2-4h8l2 4"/><circle cx="16" cy="18" r="6"/>',
  input:'<path d="m9 3 17 15-10 1-5 10z"/>',
  network:'<path d="M3 11a21 21 0 0 1 26 0M7 16a15 15 0 0 1 18 0M11 21a8 8 0 0 1 10 0"/><circle cx="16" cy="27" r="1"/>',
  settings:'<path d="m13 3-1 4-4 2-4-1-2 5 3 3v1l-3 3 2 5 4-1 4 2 1 4h6l1-4 4-2 4 1 2-5-3-3v-1l3-3-2-5-4 1-4-2-1-4z"/><circle cx="16" cy="16.5" r="5"/>',
  back:'<path d="m19 7-9 9 9 9"/>',right:'<path d="m13 7 9 9-9 9"/>',arrow:'<path d="M5 16h22m-8-8 8 8-8 8"/>',info:'<circle cx="16" cy="16" r="12"/><path d="M16 14v9M16 9v1"/>',
  mic:'<rect x="11" y="3" width="10" height="17" rx="5"/><path d="M6 14v2a10 10 0 0 0 20 0v-2M16 26v4M11 30h10"/>',micOff:'<path d="M12 7V6a4 4 0 0 1 8 0v9M8 12v4a8 8 0 0 0 14 5M24 13v3M16 24v6M11 30h10M3 3l26 26"/>',
  speaker:'<path d="M4 12h6l8-7v22l-8-7H4zM23 11a8 8 0 0 1 0 10M27 7a14 14 0 0 1 0 18"/>',speakerOff:'<path d="M4 12h6l8-7v22l-8-7H4zM24 13l6 6M30 13l-6 6"/>',
  touch:'<path d="M12 16V6a3 3 0 0 1 6 0v10l3-3a3 3 0 0 1 5 3l-5 11a5 5 0 0 1-4 3h-3a5 5 0 0 1-4-2L4 20a3 3 0 0 1 4-4l4 4M3 6l-2 3 2 3M27 4l3 3-3 3"/>',copy:'<rect x="10" y="10" width="17" height="18" rx="2"/><path d="M21 10V4H5v18h5"/>',paste:'<path d="M11 6H6v23h20V6h-5"/><rect x="11" y="3" width="10" height="6" rx="2"/><path d="M11 15h10M11 21h7"/>',undo:'<path d="M5 7v10h10M5 17a11 11 0 1 1 4 10"/>',
  volDown:'<path d="M3 12h5l8-6v20l-8-6H3zM22 16h8"/>',volUp:'<path d="M3 12h5l8-6v20l-8-6H3zM22 16h8M26 12v8"/>',muteKey:'<path d="M3 12h5l8-6v20l-8-6H3zM23 12l7 8M30 12l-7 8"/>',play:'<path d="m10 5 17 11-17 11z"/>',capture:'<path d="M12 4H4v8M20 4h8v8M28 20v8h-8M12 28H4v-8"/><rect x="9" y="9" width="14" height="14" rx="2"/>',lock:'<rect x="6" y="14" width="20" height="15" rx="3"/><path d="M10 14V8a6 6 0 0 1 12 0v6M16 20v4"/>',
  check:'<path d="m6 17 7 7L27 8"/>',eye:'<path d="M2 16S7 7 16 7s14 9 14 9-5 9-14 9S2 16 2 16z"/><circle cx="16" cy="16" r="4"/>',eyeOff:'<path d="M3 3l26 26M10 8C5 11 2 16 2 16s5 9 14 9c3 0 6-1 8-3M17 7c8 0 13 9 13 9l-4 5"/>',refresh:'<path d="M27 11a12 12 0 1 0 0 11M27 3v9h-9"/>',shift:'<path d="m3 15 13-12 13 12h-8v14H11V15z"/>',erase:'<path d="M12 7h17v18H12L2 16zM18 12l7 8M25 12l-7 8"/>'
};
const modes = ['display','audio','camera','input','network'];
const pages = ['home',...modes,'settings'];
const aps = [{id:'lab',name:'Mosaico Lab',secure:true,signal:'strong'},{id:'studio',name:'Studio 2.4G',secure:true,signal:'good'},{id:'guest',name:'Guest',secure:false,signal:'good'},{id:'workshop',name:'Workshop',secure:true,signal:'weak'}];
const layers = VIBE_KEYBOARD_LAYERS;
const query = new URLSearchParams(location.search);
let language = query.get('lang') === 'en' ? 'en' : 'zh';
let loadedInput;
try { loadedInput=loadInputPreferences(window.localStorage); } catch { loadedInput=loadInputPreferences(null); }
let inputPreferences=loadedInput.preferences;
let inputStorageAvailable=loadedInput.available;
const initial = () => ({page:'home',mode:'audio',lastMode:'audio',history:[],scenario:'live',usbEnabled:true,guideOS:'mac',shortcutOS:inputPreferences.shortcutOS,cameraHostFeed:'real',audioHostFeed:'both',brightness:80,micMuted:false,spkMuted:false,inputTab:inputPreferences.inputTab,shortcutKeys:[...inputPreferences.keys],keyDraft:null,editIndex:0,keyGroup:'office',editMoved:null,help:null,feedback:null,displayFeed:'waiting',displayHint:false,cameraTab:'real',cameraModule:true,sign:'clock',drawing:[],ink:'#f4f4ee',modal:null,switching:null,joinOutcome:'success',wifi:{ssid:'Mosaico Lab',saved:true,connected:true,scanning:false,status:'idle',target:null,password:'',visible:false,layer:'lower',error:null}});
let s = initial();
if (['live','idle','offline'].includes(query.get('scenario'))) s.scenario = query.get('scenario');
const jobs = new Map();
const touches = new Map();
let drawingPointer = null;
let displayPointer = null;
let sortPointer=null;
let suppressEditClickUntil=0;
let lastRenderedPage = null;
let navigationDirection = 'forward';
const renderedSelection = {platform:s.guideOS,camera:s.cameraTab,input:s.inputTab};
const screen = document.querySelector('#essential-screen');
const t = (key,args={}) => Object.entries(args).reduce((text,[k,v])=>text.replaceAll(`{${k}}`,v),copy[language][key]||key);
const esc = text => String(text).replace(/[&<>"']/g,ch=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[ch]));
const icon = name => ['help','language'].includes(name)?vibeIcon(name):`<svg class="icon" viewBox="0 0 32 32" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${paths[name]||paths.info}</svg>`;
function instrument(mode,cls='',running=active()) {
  const drawings={
    display:'<rect x="13" y="17" width="102" height="69" rx="8"/><path d="M44 106h40M64 87v19"/><path class="signal-line" d="M25 68h20l12-24 14 16 13-11h19"/><circle class="signal-node" cx="103" cy="49" r="3"/>',
    audio:`${[24,46,76,104,74,44,24].map((height,i)=>`<path class="instrument-bar" style="--delay:${i*-.13}s" d="M${22+i*14} ${64-height/2}v${height}"/>`).join('')}`,
    camera:'<rect x="13" y="29" width="102" height="77" rx="15"/><path d="m37 29 8-14h38l8 14"/><circle cx="64" cy="67" r="25"/><circle class="lens-iris" cx="64" cy="67" r="13"/><circle class="signal-node" cx="103" cy="43" r="3"/>',
    input:'<path d="m42 19 52 45-32 4-13 36z"/><path class="pointer-trail" d="M23 49h-9M26 67l-12 6M32 87l-6 8"/>',
    network:'<path class="wifi-arc arc-a" d="M11 43a83 83 0 0 1 106 0"/><path class="wifi-arc arc-b" d="M28 64a56 56 0 0 1 72 0"/><path class="wifi-arc arc-c" d="M46 85a28 28 0 0 1 36 0"/><circle class="signal-node" cx="64" cy="106" r="4"/>'
  };
  return `<svg class="ess-instrument instrument-${mode} ${cls}${running?' is-running':''}" viewBox="0 0 128 128" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${drawings[mode]||drawings.display}</svg>`;
}
const button = (action,body,cls='',value='',attrs='') => `<button type="button" class="${cls}" data-action="${action}"${value!==''?` data-value="${esc(value)}"`:''} ${attrs}>${body}</button>`;
const vibeWifi = createVibeWifiUI({t,esc,button,icon});
const connected = () => s.scenario!=='offline' && s.usbEnabled;
const active = () => connected() && s.scenario==='live';
const displayLive = () => s.mode==='display' && active() && s.displayFeed==='live';
const sharing = () => s.mode==='network' && active() && s.wifi.connected;
const cameraUsing = feed => s.mode==='camera'&&active()&&[feed,'both'].includes(s.cameraHostFeed);
const speakerStreaming = () => s.mode==='audio'&&active()&&['output','both'].includes(s.audioHostFeed);
const microphoneStreaming = () => s.mode==='audio'&&active()&&['input','both'].includes(s.audioHostFeed);
const busy = () => active() && (s.mode==='audio'&&(speakerStreaming()||microphoneStreaming())||s.mode==='camera'&&s.cameraHostFeed!=='none'||s.mode==='display'&&displayLive()||s.mode==='network'&&sharing());
const connectionLabel = () => t(!s.usbEnabled?'usbDetached':connected()?'connected':'noComputer');
const headerIcon = (action,image,label,attrs='') => button(action,icon(image),'header-icon','',`aria-label="${t(label)}" ${attrs}`);
const header = (title,action=null,image='info',label='info',attrs='') => `<header class="device-header page-header">${headerIcon('back','back','back')}<h2 class="page-title">${t(title)}</h2>${action?headerIcon(action,image,label,attrs):'<span></span>'}</header>`;
const status = (text,on=false) => `<p class="ess-status${on?' active':''}"><i class="status-dot"></i>${text}</p>`;
const detailRow = (label,value) => `<div><dt>${t(label)}</dt><dd>${value}</dd></div>`;

function schedule(name,ms,callback) {
  cancelJob(name);
  const token = setTimeout(()=>{if(jobs.get(name)!==token)return;jobs.delete(name);callback();},ms);
  jobs.set(name,token);
}
function cancelJob(name) { clearTimeout(jobs.get(name)); jobs.delete(name); }
function cancelAll() {
  for(const name of jobs.keys())cancelJob(name);
  s.switching=null;s.wifi.scanning=false;
  if(s.wifi.status==='joining')s.wifi.status='idle';
  touches.clear();drawingPointer=null;displayPointer=null;clearSort();
}
function announce(text) { document.querySelector('#essential-announcer').textContent=text; }
function navigate(page) { navigationDirection='forward';if(s.page!==page)s.history.push(s.page);s.page=page;s.modal=null;s.feedback=null; }
function enterMode(mode) {
  navigationDirection='forward';
  s.mode=mode;s.page=mode;s.history=[];s.modal=null;s.feedback=null;
  s.help=null;s.keyDraft=null;
  if(mode!=='network')s.lastMode=mode;
  if(displayLive())showDisplayHint();
}
function showDisplayHint() {
  s.displayHint=true;
  schedule('display-hint',3000,()=>{s.displayHint=false;screen.querySelector('.ess-display-hint')?.remove();});
}
function switchMode(mode) {
  s.modal=null;
  const wasEnabled=s.usbEnabled;s.usbEnabled=true;
  if(s.scenario==='offline'||mode===s.mode&&wasEnabled){enterMode(mode);render();return;}
  s.switching=mode;render();
  schedule('mode',1000,()=>{s.switching=null;enterMode(mode);render();announce(`${t('open')} ${t(mode)}`);screen.querySelector('.header-icon')?.focus({preventScroll:true});});
}
function requestMode(mode) {
  if(mode!==s.mode&&busy())openModal('switch',{target:mode});
  else switchMode(mode);
}
function openModal(kind,fields={}) {
  const el=document.activeElement;
  const focus=el?.closest('#essential-screen')&&el.dataset.action?{action:el.dataset.action,value:el.dataset.value}:null;
  s.modal={kind,focus,...fields};render();
}
function closeModal() {
  const modal=s.modal;if(!modal)return;
  s.modal=modal.parent||null;render();
  if(!s.modal&&modal.focus){[...screen.querySelectorAll('[data-action]')].find(el=>el.dataset.action===modal.focus.action&&el.dataset.value===modal.focus.value)?.focus({preventScroll:true});}
}
function back() {
  if(s.modal){closeModal();return;}
  if(s.switching)return;
  if(s.page==='input-edit'){if(editDirty()){openModal('discard-edit');return;}leaveKeyEditor();return;}
  if(s.page==='troubleshoot'&&s.help){if(s.help.outcome){s.help.outcome=false;render();return;}if(s.help.step>0){s.help.step--;render();return;}finishHelp();return;}
  if(s.page==='maintenance'){restart();return;}
  if(s.page==='password'){cancelJob('join');s.wifi.status='idle';s.wifi.password='';s.wifi.error=null;}
  cancelJob('scan');s.wifi.scanning=false;
  navigationDirection='back';s.page=s.history.pop()||'home';s.feedback=null;
  if(s.page==='home'){s.history=[];s.displayHint=false;cancelJob('display-hint');}
  render();
}
function previewPage(page) {
  navigationDirection='forward';
  if(s.page==='password'){s.wifi.password='';s.wifi.error=null;}
  cancelAll();s.modal=null;s.history=[];s.feedback=null;s.keyDraft=null;s.help=null;
  if(modes.includes(page)){s.mode=page;if(page!=='network')s.lastMode=page;}
  s.page=page;
  if(displayLive())showDisplayHint();
  render();
}
function restart() { cancelAll();s.usbEnabled=true;s.mode=s.mode==='network'?s.lastMode:s.mode;s.page='home';s.history=[];s.modal=null;render(); }

function modeSummary() {
  if(!s.usbEnabled)return {label:'usbPaused',running:false};
  if(!connected())return {label:'connectToUse',running:false};
  if(s.mode==='audio'){const output=speakerStreaming()&&!s.spkMuted,input=microphoneStreaming()&&!s.micMuted;return {label:output&&input?'audioAndMic':output?'playing':input?'micLive':speakerStreaming()||microphoneStreaming()?'muted':'audioIdle',running:output||input};}
  if(s.mode==='display')return {label:displayLive()?'pictureLive':s.displayFeed==='permission'?'displayPermission':s.displayFeed==='driver'?'displayDriver':'displayWaiting',running:displayLive()};
  if(s.mode==='camera')return {label:cameraUsing('real')||cameraUsing('sign')?'cameraInUse':'cameraWaiting',running:cameraUsing('real')||cameraUsing('sign')};
  if(s.mode==='network')return {label:!s.wifi.saved?'wifiNotSet':!s.wifi.connected?'wifiDisconnected':sharing()?'sharing':'waitingNetwork',running:sharing()};
  return {label:'ready',running:false};
}
function home() {
  const summary=modeSummary(),action=s.usbEnabled?'openControls':'resumeUsb';
  return `<header class="device-header"><span class="device-brand">PORT</span>${button('help-start',`<i></i>${connectionLabel()}`,`device-status ess-connection-help ${!connected()?'is-offline':''}`,'usb',`aria-label="${t('usbHelp')} · ${connectionLabel()}"`)}${headerIcon('settings','settings','settings')}</header><div class="home-body">${button('mode',`<span class="ess-hero-copy"><span class="current-label${summary.running?' is-running':''}"><i class="status-dot"></i>${t(summary.label)}</span><span class="ess-hero-title">${t(s.mode)}</span><span class="ess-hero-open">${t(action)}<span>${icon('arrow')}</span></span></span>${instrument(s.mode,'hero-instrument',summary.running)}`,'ess-mode-hero',s.mode,`aria-label="${t(action)} · ${t(s.mode)} · ${t(summary.label)}"`)}<p class="switch-label">${t('switchMode')}</p><div class="quick-modes">${modes.filter(mode=>mode!==s.mode).map(mode=>button('mode',`${icon(mode)}<span>${t(mode)}</span>`,'quick-mode',mode)).join('')}</div></div>`;
}
function displayPage() {
  if(displayLive())return `<div class="ess-full-display" data-display tabindex="0" role="application" aria-label="${t('display')}"><div class="ess-desktop"><div class="ess-desktop-menu"><span>${t('desktopTitle')}</span><span>10:24</span></div><div class="ess-desktop-window"><div class="ess-desktop-titlebar"><i></i><i></i><i></i></div><div class="ess-desktop-content"><p>${t('desktopDay')}</p><h3>${t('desktopHeadline').replace('\n','<br>')}</h3><div class="ess-desktop-task"><i></i>${t('desktopTask1')}</div><div class="ess-desktop-task"><i></i>${t('desktopTask2')}</div></div></div></div><div class="ess-display-cursor"><svg viewBox="0 0 28 36"><path d="m3 2 22 19-12 1-6 11z"/></svg></div>${s.displayHint?`<p class="ess-display-hint">${t('displayBackHint')}</p>`:''}</div>`;
  const permission=connected()&&['permission','driver'].includes(s.displayFeed);
  const title=!connected()?'noComputer':permission?s.displayFeed==='permission'?'displayPermission':'displayDriver':'displayWaiting';
  const body=!connected()?'displayUnpluggedBody':permission?s.displayFeed==='permission'?'displayPermissionBody':'displayDriverBody':'displayWaitingBody';
  return `${header('display','display-troubleshoot','help','troubleshoot')}<div class="essential-screen-body ess-guide"><section class="ess-wait-card">${instrument('display','display-instrument',false)}<h3>${t(title)}</h3><p>${connected()&&!permission?t(s.guideOS==='mac'?'macHint':'winHint'):t(body)}</p></section>${button('display-help',`${icon('usb')}${t('connectionGuide')}${icon('arrow')}`,'primary')}</div>`;
}
function audioPage() {
  const output=speakerStreaming(),input=microphoneStreaming();
  const headline=!connected()?'connectComputer':output?s.spkMuted?'speakerMuted':'playing':input?s.micMuted?'microphoneMuted':'micLive':'audioIdle';
  const wave=[20,33,47,28,57,75,40,63,85,53,35,69,47,94,67,43,77,56,35,64,47,28,43,19,35,57,40,23];
  return `${header('audio','audio-help','help','troubleshoot')}<div class="audio-body"><section class="ess-card ess-audio-stage">${status(t(headline),output||input)}<div class="volume-block"><div class="volume-copy"><p class="volume-label">${t('computerVolume')}</p><div class="volume-number" ${connected()?`role="meter" aria-label="${t('computerVolume')}" aria-valuemin="0" aria-valuemax="100" aria-valuenow="64"`:`aria-label="${t('computerVolume')} · ${t('noComputer')}"`}>${connected()?'64<span>%</span>':'—'}</div></div><span class="ess-volume-icon">${icon(s.spkMuted?'speakerOff':'speaker')}</span></div><div class="waveform ${!output||s.spkMuted?'quiet':''}" aria-hidden="true">${wave.map((height,index)=>`<i style="--height:${height}%;--delay:-${(index*.17).toFixed(2)}s"></i>`).join('')}</div><p class="readonly-hint">${icon('lock')}${t('followsComputer')}</p></section><div class="mute-controls">${['mic','speaker'].map(type=>{const muted=type==='mic'?s.micMuted:s.spkMuted;return button(`mute-${type}`,`<span class="ess-control-icon">${icon(muted?type==='mic'?'micOff':'speakerOff':type)}</span><span class="mute-copy"><span class="mute-name">${t(type)}</span><span class="mute-state">${t(muted?'muted':type==='mic'?input?'micLive':'notInUse':output?'soundOn':'notInUse')}</span></span>`,'mute-control','',`aria-pressed="${muted}" aria-label="${t(type==='mic'?muted?'unmuteMic':'muteMic':muted?'unmuteSpeaker':'muteSpeaker')}"`);}).join('')}</div></div>`;
}
function cameraPicture() {
  return `<svg viewBox="0 0 320 240" role="img" aria-label="Simulated camera preview"><rect width="320" height="240" fill="#7e8b82"/><rect x="21" y="16" width="153" height="135" rx="3" fill="#bcc7b5"/><path d="M95 16v135M21 79h153" stroke="#687769" stroke-width="5"/><rect y="170" width="320" height="70" fill="#575e53"/><path d="m19 184 200-4 59 36H0z" fill="#b9ae98"/><path d="M87 114h115l14 72H76z" fill="#222c29"/><path d="M97 124h95l10 51H88z" fill="#647e75"/><path d="m70 188 153-3 19 12H51z" fill="#c8cabd"/><rect x="241" y="135" width="48" height="60" rx="7" fill="#b2bca3"/><path d="M264 142v-66M264 112q-45-10-32-39 34 7 32 39M264 99q-3-36 25-42 10 30-25 42M265 132q7-31 32-31 0 26-32 31" fill="#3b5944"/><rect x="20" y="197" width="63" height="12" rx="2" fill="#83745e"/><rect x="31" y="187" width="53" height="10" rx="2" fill="#d3c9ad"/></svg>`;
}
function drawingSvg(cls='',interactive=false) {
  return `<svg class="${cls}" viewBox="0 0 640 480" ${interactive?'data-draw tabindex="0" role="img" aria-label="Drawing canvas"':''}>${interactive&&!s.drawing.length?`<g class="ess-draw-placeholder" fill="currentColor"><text x="320" y="245" text-anchor="middle" font-size="31">${language==='zh'?'在这里写写画画':'Make your mark'}</text></g>`:''}${s.drawing.map(path=>`<polyline points="${path.points.map(point=>point.join(',')).join(' ')}" stroke="${path.color}" stroke-width="7" fill="none" stroke-linecap="round" stroke-linejoin="round"/>`).join('')}</svg>`;
}
function signPicture() {
  if(s.sign==='draw')return `<div class="ess-sign-picture">${drawingSvg()}</div>`;
  if(s.sign==='clock')return `<div class="ess-sign-picture"><span class="sign-clock">10<span class="clock-separator">:</span>24</span></div>`;
  return `<div class="ess-sign-picture">${s.sign==='air'?'<div class="sign-main sign-air"><i></i>ON AIR</div>':`<div class="sign-main">${t('brb')}</div>`}</div>`;
}
function cameraPage() {
  const sign=s.cameraTab==='sign',using=cameraUsing(sign?'sign':'real');
  const preview=sign?signPicture():!s.cameraModule?`<div class="ess-camera-empty">${icon('camera')}<h3>${t('cameraMissing')}</h3><p>${t('cameraMissingBody')}</p>${button('camera-tab',`${icon('air')}${t('previewSign')}`,'secondary','sign')}</div>`:`<div class="ess-camera-picture">${cameraPicture()}</div>`;
  const badge=sign||s.cameraModule?`<span class="ess-camera-badge${using?' is-live':''}">${using?'<i class="status-dot"></i>':''}${t(using?'cameraInUse':!connected()?'previewOffline':'previewOnly')}</span>`:'';
  return `${header('camera','camera-help','help','troubleshoot')}<div class="essential-screen-body ess-camera"><div class="ess-camera-preview ${sign?'':'is-real'}" ${sign?'data-sign-swipe':''}>${preview}${badge}${sign?`<span class="ess-camera-compat">${t('cameraSignHint')}</span>`:''}</div>${sign?`<div class="ess-sign-presets" role="group" aria-label="Sign presets">${[['clock','clock'],['air','onAir'],['away','away'],['draw','draw']].map(([value,label])=>button('sign',`${icon({clock:'clock',air:'air',away:'away',draw:'pen'}[value])}<span>${t(label)}</span>`,'',value,`aria-pressed="${s.sign===value}"`)).join('')}</div>`:`<p class="ess-hint">${icon('usb')}<span>${t(connected()?'cameraRealHint':'connectComputer')}</span></p>`}<div class="ess-segment ess-camera-tabs" role="group" aria-label="${t('previewOnly')}">${['real','sign'].map(tab=>button('camera-tab',`${icon(tab==='real'?'camera':'air')}${t(tab==='real'?'cameraReal':'cameraSign')}`,'',tab,`aria-pressed="${s.cameraTab===tab}"`)).join('')}</div></div>`;
}
function drawPage() {
  return `${header('draw','undo-draw','undo','undo',s.drawing.length?'':'disabled')}<div class="ess-draw-body">${drawingSvg('ess-draw-canvas',true)}<div class="ess-draw-actions">${button('clear-draw',`${icon('trash')}${t('clear')}`,'secondary','',s.drawing.length?'':'disabled')}${button('ink',`<i class="ess-ink-swatch" style="--ink-color:${s.ink}"></i>${t('ink')}`,'secondary')}${button('back',`${icon('check')}${t('done')}`,'primary')}</div></div>`;
}
function networkPage() {
  if(!s.wifi.saved)return `${header('network','network-help','help','troubleshoot')}<div class="essential-screen-body"><section class="ess-network-empty">${instrument('network','empty-instrument',false)}<h3>${t('wifiNotSet')}</h3><p>${t('wifiNotSetBody')}</p>${button('wifi',`${icon('network')}${t('chooseWifi')}${icon('arrow')}`,'primary')}</section></div>`;
  const live=sharing(),known=connected()&&s.wifi.connected;
  const label=!s.wifi.connected?'wifiDisconnected':!connected()?'noComputer':live?'sharing':'waitingNetwork';
  const hint=!s.wifi.connected?'networkLostNotice':!connected()?'networkOfflineNotice':live?'networkNotice':'networkWaitingNotice';
  return `${header('network','network-help','help','troubleshoot')}<div class="essential-screen-body ess-network"><section class="ess-network-state"><div class="ess-link-flow ${live?'is-flowing':''}" aria-hidden="true"><span>${icon('network')}</span><i></i><span>${icon('usb')}</span></div><h3 class="${live?'is-live':''}">${t(label)}</h3></section>${button('wifi',`<span class="ess-control-icon">${icon('network')}</span><span class="ess-row-copy"><span class="ess-row-title">${esc(s.wifi.ssid)}</span><span class="ess-row-sub">${t(s.wifi.connected?'wifiConnected':'wifiLost')}</span></span>${icon('right')}`,'ess-card ess-network-row')}${button('network-rates',`${[['download','84.6'],['upload','12.4']].map(([name,value])=>`<span class="ess-traffic-item">${icon(name)}<span>${live?value:known?'0':'—'}${known?' Mbps':''}</span></span>`).join('')}${icon('right')}`,'ess-traffic-summary','',`aria-label="${t('trafficDetails')}"`)}<p class="ess-network-notice">${icon('info')}<span>${t(hint)}</span></p></div>`;
}
function settingsPage() {
  return `${header('settings')}<div class="essential-screen-body ess-settings"><div class="ess-card ess-settings-group">${button('wifi',`<span class="ess-control-icon">${icon('network')}</span><span class="ess-row-copy"><span class="ess-row-title">Wi-Fi</span><span class="ess-row-sub">${s.wifi.saved?esc(s.wifi.ssid):t('wifiNone')}</span></span>${s.wifi.saved&&!s.wifi.connected?`<span class="setting-value is-warning">${t('connectionLost')}</span>`:''}${icon('right')}`,'ess-setting-row wifi-row')}${button('language',`<span class="ess-control-icon">${icon('language')}</span><span class="setting-label">${t('language')}</span><span class="setting-value">${t('languageName')}</span>${icon('right')}`,'ess-setting-row')}</div><section class="ess-card ess-brightness-panel"><div class="ess-brightness-label">${icon('sun')}<span>${t('brightness')}</span><output data-brightness-output>${s.brightness}%</output></div><div class="ess-brightness-controls">${button('brightness-step','−','brightness-step','-5',`aria-label="${t('brightness')} −" ${s.brightness<=10?'disabled':''}`)}<input data-brightness type="range" min="10" max="100" step="5" value="${s.brightness}" style="--fill:${(s.brightness-10)/.9}%" aria-label="${t('brightness')}">${button('brightness-step','+','brightness-step','5',`aria-label="${t('brightness')} +" ${s.brightness>=100?'disabled':''}`)}</div></section>${button('support',`<span class="ess-control-icon">${icon('help')}</span><span class="setting-label">${t('helpAndDevice')}</span>${icon('right')}`,'ess-card ess-maintenance-row')}</div>`;
}
function languagePage() {
  return `${header('language')}<div class="essential-screen-body"><div class="ess-language-list">${[['zh','简体中文'],['en','English']].map(([value,label])=>button('language-pick',`<span class="ess-language-symbol">${value==='zh'?'文':'A'}</span><span>${label}</span>${language===value?icon('check'):''}`,'ess-language-option',value,`aria-pressed="${language===value}"`)).join('')}</div></div>`;
}
function aboutPage() {
  const address=!s.wifi.connected?'—':sharing()?t('addressShared'):'192.168.1.100';
  return `${header('deviceMaintenance')}<div class="essential-screen-body"><div class="ess-card ess-about-rows">${[['deviceId','PORT-607E'],['firmware','0.2.51'],['deviceAddress',address]].map(([label,value])=>`<div class="ess-about-row"><span>${t(label)}</span><span>${value}</span></div>`).join('')}</div>${status(connectionLabel(),connected())}<div class="ess-about-actions">${button(s.usbEnabled?'usb-off':'usb-on',`${icon('usb')}${t(s.usbEnabled?'usbOff':'usbOn')}`,'secondary')}${button('vibe',`${icon('settings')}Vibe Mode`,'secondary')}</div></div>`;
}
function scanWifi() {
  if(s.wifi.scanning)return;
  s.wifi.scanning=true;render();schedule('scan',700,()=>{s.wifi.scanning=false;render();});
}
function wifiPage() { return vibeWifi.list(s.wifi,aps,{sharing:sharing()}); }
function wifiDetailPage() {
  const ap=aps.find(ap=>ap.name===s.wifi.ssid)||s.wifi.target;
  return ap?vibeWifi.details(s.wifi,ap,{sharing:sharing()}):wifiPage();
}
function passwordMessage() { return s.wifi.error?t(s.wifi.error):s.wifi.password.length>0&&s.wifi.password.length<8?t('passwordShort'):t('passwordHint'); }
function passwordValid() { return s.wifi.password.length>=8&&s.wifi.password.length<=64; }
function passwordPage() { return vibeWifi.password(s.wifi,passwordMessage(),passwordValid()); }

function startJoin(ap,{saved=false}={}) {
  if(s.wifi.status==='joining'||!ap)return;
  if(ap.secure&&!saved&&!passwordValid())return;
  s.wifi.target=ap;s.wifi.status='joining';s.wifi.error=null;s.modal=null;
  if(s.page!=='password')navigate('password');
  const outcome=!ap.secure&&s.joinOutcome==='password'?'success':s.joinOutcome;
  render();
  schedule('join',1100,()=>{
    if(outcome!=='success'){
      if(outcome==='missing'&&(saved||!ap.secure)){
        s.wifi.status='idle';s.page=s.history.pop()||'wifi';openModal('wifi-missing',{target:ap.id,saved});return;
      }
      s.wifi.status='error';s.wifi.error=outcome==='password'?saved?'savedPasswordExpired':'wrongPassword':'networkNotFound';
      if(saved){s.wifi.password='';s.wifi.visible=false;s.wifi.layer='lower';}
      render();focusPassword();return;
    }
    s.wifi.ssid=ap.name;s.wifi.saved=true;s.wifi.connected=true;s.wifi.status='idle';s.wifi.password='';s.wifi.error=null;
    const network=s.history.lastIndexOf('network');
    if(network>=0){s.page='network';s.history=s.history.slice(0,network);}
    else s.page=s.history.pop()||'wifi';
    render();announce(`${ap.name} ${t('wifiConnected')}`);
  });
}
function chord(key) {
  const mac=s.shortcutOS==='mac',mod=mac?'⌘':'Ctrl + ';
  return {copy:`${mod}C`,paste:`${mod}V`,cut:`${mod}X`,undoKey:`${mod}Z`,redo:mac?'⌘ ⇧ Z':'Ctrl + Y',selectAll:`${mod}A`,save:`${mod}S`,find:`${mod}F`,switchApp:mac?'⌘ Tab':'Alt + Tab',enterKey:'Enter',escapeKey:'Esc',backspace:'Backspace',volDown:'VOL −',volUp:'VOL +',muteKey:'MUTE',play:'PLAY / PAUSE',capture:mac?'⌘ ⇧ 4':'Win + Shift + S',lock:mac?'⌃ ⌘ Q':'Win + L'}[key];
}
const shortcutIcon = key => icon(({undoKey:'undo',backspace:'erase'})[key]||key);
function inputFeedback() { return s.feedback==='keysSaved'?t(inputStorageAvailable?connected()?'keysSaved':'keysSavedOffline':connected()?'keysApplied':'keysAppliedOffline'):!connected()?t(s.inputTab==='keys'?'noComputer':'connectComputer'):s.feedback?.key?`${t('sent')} ${chord(s.feedback.key)}`:s.feedback?t(s.feedback):t(s.inputTab==='keys'?'keysReady':'padReady'); }
function feedbackMarkup() { return `<p class="input-feedback${s.feedback?' has-feedback':''}" aria-live="polite">${icon(!connected()&&s.feedback!=='keysSaved'?'usb':s.feedback?'check':s.inputTab==='keys'?'input':'touch')}<span>${inputFeedback()}</span></p>`; }
function inputPage() {
  const disabled=connected()?'':'disabled';
  return `<header class="device-header input-header">${headerIcon('back','back','back')}<div class="input-tabs" role="group" aria-label="${t('input')}">${['pad','keys'].map(tab=>button('input-tab',t(tab==='pad'?'trackpad':'shortcuts'),'input-tab',tab,`aria-pressed="${s.inputTab===tab}"`)).join('')}</div>${button('input-platform',`${s.shortcutOS==='mac'?'Mac':'Win'}${icon('down')}`,'os-button','',`aria-label="${t('shortcutLayout')} · ${s.shortcutOS==='mac'?'Mac':'Windows'}" aria-haspopup="dialog"`)}</header><div class="input-body${s.inputTab==='keys'?' ess-key-body':''}">${s.inputTab==='pad'?`<div class="touchpad" data-pad role="application" aria-label="${t('trackpad')}" tabindex="${connected()?0:-1}" aria-disabled="${!connected()}"><span class="pad-center-mark">${icon('touch')}</span><p class="pad-guidance">${t('padLine1')}<br>${t('padLine2')}</p><span class="pad-contact"></span></div><div class="mouse-buttons">${button('mouse',`${icon('leftMouse')}${t('leftClick')}`,'mouse-button','left',disabled)}${button('mouse',`${icon('rightMouse')}${t('rightClick')}`,'mouse-button','right',disabled)}</div>${feedbackMarkup()}`:`<div class="key-grid">${s.shortcutKeys.map(key=>button('key',`${shortcutIcon(key)}<span>${t(key)}</span>`,`macro-key${s.feedback?.key===key&&performance.now()-s.feedback.sentAt<700?' is-sent':''}`,key,`${disabled} aria-label="${t(key)} · ${chord(key)}"`)).join('')}</div><div class="ess-key-footer">${button('edit-keys',`${icon('pen')}${t('editKeys')}`,'secondary ess-edit-entry')}${feedbackMarkup()}</div>`}</div>`;
}
function persistInput() {
  const value={version:1,shortcutOS:s.shortcutOS,inputTab:s.inputTab,keys:s.shortcutKeys};
  let result;try {result=storeInputPreferences(value,window.localStorage);} catch {result=storeInputPreferences(value,null);}
  inputPreferences=result.preferences;inputStorageAvailable=result.available;
}
function editDirty() { return !!s.keyDraft?.some((key,index)=>key!==s.shortcutKeys[index]); }
function leaveKeyEditor(saved=false) {
  if(saved){s.shortcutKeys=[...s.keyDraft];persistInput();}
  s.keyDraft=null;s.editMoved=null;s.page=s.history.pop()||'input';s.modal=null;s.feedback=saved?'keysSaved':null;render();screen.querySelector('[data-action="edit-keys"]')?.focus({preventScroll:true});
}
function inputEditPage() {
  const keys=s.keyDraft||s.shortcutKeys;
  return `${header('editShortcuts')}<div class="essential-screen-body ess-edit-body"><p class="ess-editor-hint">${t('editHint')}</p><div class="ess-edit-grid">${keys.map((key,index)=>button('edit-key',`${shortcutIcon(key)}<span>${t(key)}</span><i class="ess-drag-grip">${icon('grip')}</i>`,`ess-edit-key${s.editMoved===index?' is-just-moved':''}`,String(index),`aria-label="${t('inputEditPosition',{position:index+1,key:t(key)})}"`)).join('')}</div><div class="sheet-actions">${button('default-keys',t('defaults'),'secondary','',keys.every((key,index)=>key===DEFAULT_SHORTCUTS[index])?'disabled':'')}${button('save-keys',t('saveKeys'),'primary')}</div></div>`;
}
function keyPickerPage() {
  const current=s.keyDraft?.[s.editIndex];
  return `${header('chooseKey')}<div class="essential-screen-body ess-picker-body"><div class="ess-key-categories" role="group" aria-label="${t('chooseKey')}">${Object.keys(SHORTCUT_GROUPS).map(group=>button('key-category',t(group),'',group,`aria-pressed="${s.keyGroup===group}"`)).join('')}</div><p class="ess-editor-hint">${t('swapHint')}</p><div class="ess-choice-grid">${SHORTCUT_GROUPS[s.keyGroup].map(key=>button('pick-key',`${shortcutIcon(key)}<span>${t(key)}</span>`,'ess-choice-key',key,`aria-pressed="${key===current}" aria-label="${t(key)} · ${chord(key)}"`)).join('')}</div></div>`;
}
function startHelp(topic) {
  if(!HELP_TOPICS.some(item=>item.id===topic))return;
  const origin=s.page==='troubleshoot'?s.help.origin:s.page;
  s.modal=null;
  s.help={topic,step:0,outcome:false,origin};
  if(s.page!=='troubleshoot')navigate('troubleshoot');render();
}
function finishHelp() {
  s.help=null;s.modal=null;s.page=s.history.pop()||'support';s.feedback=null;render();
}
function supportPage() {
  return `${header('helpAndDevice')}<div class="essential-screen-body ess-support-body"><div class="ess-symptom-grid">${HELP_TOPICS.map(topic=>button('help-start',`${icon(topic.icon)}<span>${t(topic.label)}</span>`,'ess-symptom',topic.id)).join('')}</div>${button('about',`${icon('settings')}<span>${t('deviceMaintenance')}</span>${icon('right')}`,'secondary ess-support-device')}</div>`;
}
function helpStep() {
  const topic=HELP_TOPICS.find(item=>item.id===s.help?.topic)||HELP_TOPICS[0];
  let step=topic.steps[s.help?.step||0];
  if(s.help?.step===0&&topic.mode&&s.mode!==topic.mode)step={title:{[language]:t('needMode',{mode:t(topic.mode)})},body:{[language]:t('modePrerequisite',{mode:t(s.mode)})},action:`${topic.mode}-controls`,actionLabel:'goControls'};
  else if(s.help?.step===0&&!s.usbEnabled)step={title:{[language]:t('usbPaused')},body:{[language]:t('resumeHelp')},action:'resume-usb',actionLabel:'usbOn'};
  return {topic,step};
}
function troubleshootPage() {
  const {topic,step}=helpStep(),help=s.help;
  if(help?.outcome)return `${header(topic.label)}<div class="essential-screen-body ess-help-body"><section class="ess-card ess-help-card"><div class="ess-help-heading">${icon('help')}<h3>${t('checksDone')}</h3></div><p>${topic.advice[language]}</p><p class="ess-help-manual">${t('manualHelp')}</p>${button('help-link',`${icon('settings')}${t('goDevice')}`,'secondary ess-guide-action','device')}</section><div class="sheet-actions">${button('help-other',t('otherIssues'),'secondary')}${button('help-finish',t('returnUse'),'primary')}</div></div>`;
  return `${header(topic.label)}<div class="essential-screen-body ess-help-body"><div class="ess-step-progress"><span>${t('stepOf',{step:(help?.step||0)+1})}</span><div aria-hidden="true">${[0,1,2].map(index=>`<i class="${index<=(help?.step||0)?'is-current':''}"></i>`).join('')}</div></div><section class="ess-card ess-help-card"><div class="ess-help-heading">${icon(topic.icon)}<h3>${step.title[language]}</h3></div><p>${step.body[language]}</p>${step.action?button('help-link',`${icon(step.action==='wifi'?'network':step.action==='input-layout'?'input':'arrow')}${t(step.actionLabel)}`,'secondary ess-guide-action',step.action):''}</section><div class="sheet-actions">${button('help-finish',t('resolved'),'secondary')}${button('help-next',t(help?.step===2?'stillBlocked':'nextStep'),'primary')}</div></div>`;
}
function helpLink(action) {
  if(action==='device'){navigate('about');render();}
  else if(action==='wifi'){navigate('wifi');scanWifi();}
  else if(action==='display-guide'){dispatch('display-help');}
  else if(action==='input-layout'){openModal('input-platform');}
  else if(action==='audio-details'){openModal('audio');}
  else if(action==='usb-guide')startHelp('usb');
  else if(action==='resume-usb')requestMode(s.mode);
  else if(action.endsWith('-controls'))requestMode(action.replace('-controls',''));
}

function maintenancePage() { return `<header class="device-header"><span class="device-brand">PORT</span></header><div class="ess-maintenance">${icon('settings')}<h3>Vibe Mode</h3><p>${t('maintenanceHint')}</p>${button('restart',t('restartPort'),'primary')}</div>`; }

function dialog() {
  const modal=s.modal;if(!modal)return '';
  let content='';
  const title=text=>`<h3 id="essential-dialog-title" class="ess-dialog-name">${text}</h3>`;
  const actions=(action,label)=>`<div class="sheet-actions">${button('cancel',t('cancel'),'secondary')}${button(action,t(label),'primary')}</div>`;
  if(modal.kind==='switch')content=`<p class="sheet-kicker">${icon(s.mode)}${t('busy',{mode:t(s.mode)})}</p>${title(t('switchTitle',{mode:t(modal.target)}))}<p class="sheet-description">${t('switchBody')}</p>${actions('confirm-switch','switch')}`;
  else if(modal.kind==='discard-edit')content=`${title(t('discardTitle'))}<p class="sheet-description">${t('discardBody')}</p>${actions('confirm-discard-edit','discard')}`;
  else if(modal.kind==='network-rates'){const live=sharing(),known=connected()&&s.wifi.connected;content=`${title(t('trafficDetails'))}<dl class="details-list">${detailRow('download',known?`${live?'84.6':'0'} Mbps`:'—')}${detailRow('upload',known?`${live?'12.4':'0'} Mbps`:'—')}</dl><p class="details-note">${t('trafficNote')}</p>${button('cancel',t('done'),'primary')}`;}
  else if(modal.kind==='audio')content=`${title(t('audioDetails'))}<dl class="details-list">${detailRow('sampleRate','48 kHz')}${detailRow('bitDepth','16 bit')}${detailRow('output',t('mono'))}</dl><p class="details-note">${t('audioDetailsBody')}</p>${button('cancel',t('done'),'primary')}`;
  else if(modal.kind==='display')content=`${title(t('connectionGuide'))}<div class="ess-segment ess-guide-platform" role="group" aria-label="${t('guidePlatform')}">${['mac','win'].map(value=>button('guide-platform',value==='mac'?'macOS':'Windows','',value,`aria-pressed="${s.guideOS===value}"`)).join('')}</div><div class="ess-help-steps">${[s.guideOS==='mac'?'macStep1':'winStep1',s.guideOS==='mac'?'macStep2':'winStep2','displayStep3'].map((key,index)=>`<div class="ess-help-step"><b>${index+1}</b><span>${t(key)}</span></div>`).join('')}</div>${button('cancel',t('done'),'primary')}`;
  else if(modal.kind==='input-platform')content=`${title(t('shortcutLayout'))}<p class="ess-layout-note">${t('layoutNote')}</p><div class="ess-layout-choices">${[['mac','Mac','⌘'],['win','Windows','Ctrl']].map(([value,label,modifier])=>button('shortcut-layout',`<span>${label}</span><kbd>${modifier}</kbd>${s.shortcutOS===value?icon('check'):''}`,'ess-layout-choice',value,`aria-pressed="${s.shortcutOS===value}"`)).join('')}</div><div class="sheet-actions">${button('cancel',t('cancel'),'secondary')}${button('input-troubleshoot',t('info'),'secondary')}</div>`;
  else if(modal.kind==='camera')content=`${title(t('cameraHelp'))}<div class="ess-small-list"><p>${t('cameraHelp1')}</p><p>${t('cameraHelpSelection')}</p><p>${t('cameraHelpMac')}</p></div>${button('cancel',t('done'),'primary')}`;
  else if(modal.kind==='network')content=`${title(t('networkHelp'))}<div class="ess-small-list">${['networkHelp1','networkHelp2','networkHelp3'].map(key=>`<p>${t(key)}</p>`).join('')}</div>${button('cancel',t('done'),'primary')}`;
  else if(modal.kind==='wifi-missing')content=`${title(t('joinFailed'))}<p class="ess-failed-ssid">${esc(aps.find(ap=>ap.id===modal.target).name)}</p><p class="sheet-description">${t('networkMissingBody')}</p><div class="sheet-actions">${button('choose-another',t('chooseAnother'),'secondary')}${button('retry-join',t('retry'),'primary')}</div>`;
  else {const config={clear:['clearTitle','clearBody','confirm-clear','clear'],forget:['forgetTitle','forgetBody','confirm-forget','forgetConfirm'],'usb-off':['usbOffTitle','usbOffBody','confirm-usb-off','pauseUsb'],vibe:['vibeTitle','vibeBody','confirm-vibe','enter']}[modal.kind];content=`${title(t(config[0]))}<p class="sheet-description">${t(config[1],{mode:t(s.mode)})}</p>${actions(config[2],config[3])}`;}
  return `<div class="device-overlay" data-dismiss><section class="sheet" role="dialog" aria-modal="true" aria-labelledby="essential-dialog-title">${content}</section></div>`;
}
function rootPage() { if(['input-edit','key-picker'].includes(s.page))return 'input';if(s.page==='support')return 'settings';if(s.page==='troubleshoot')return pages.includes(s.help?.origin)?s.help.origin:'settings';if(s.page==='draw')return 'camera';if(['wifi','password','wifi-detail'].includes(s.page))return s.history.includes('network')?'network':'settings';if(['language','about','brightness','maintenance'].includes(s.page))return 'settings';return s.page; }
function updateChrome(rebuild=false) {
  document.querySelector('.language-switch').setAttribute('aria-label',t('language'));
  document.querySelector('#usb-scenario').setAttribute('aria-label',t('computer'));
  document.querySelector('#display-feed').setAttribute('aria-label',t('picture'));
  document.querySelector('#camera-module').setAttribute('aria-label',t('cameraModule'));
  document.querySelector('#camera-host-feed').setAttribute('aria-label',t('cameraHostFeed'));
  document.querySelector('#audio-host-feed').setAttribute('aria-label',t('audioHostFeed'));
  document.querySelector('#join-outcome').setAttribute('aria-label',t('joinDemo'));
  document.documentElement.lang=language==='zh'?'zh-CN':'en';document.title=language==='zh'?'PORT — 极简仪器':'PORT — Essential';
  document.querySelectorAll('[data-copy]').forEach(el=>{if(el.dataset.copy==='heading')el.innerHTML=t('heading');else el.textContent=t(el.dataset.copy);});
  if(rebuild||!document.querySelector('#page-nav button'))document.querySelector('#page-nav').innerHTML=pages.map(page=>`<button type="button" data-preview-page="${page}" aria-pressed="false">${icon(page)}<span>${t(page)}</span></button>`).join('');
  document.querySelectorAll('[data-preview-page]').forEach(el=>el.setAttribute('aria-pressed',String(el.dataset.previewPage===rootPage())));
  document.querySelectorAll('[data-language]').forEach(el=>el.setAttribute('aria-pressed',String(el.dataset.language===language)));
  document.querySelector('#usb-scenario').value=s.scenario;
  document.querySelector('#feed-control').hidden=s.mode!=='display';document.querySelector('#display-feed').value=s.displayFeed;
  document.querySelector('#module-control').hidden=s.mode!=='camera';document.querySelector('#camera-module').value=s.cameraModule?'present':'missing';
  document.querySelector('#camera-host-control').hidden=s.mode!=='camera';document.querySelector('#camera-host-feed').value=s.cameraHostFeed;
  document.querySelector('#audio-host-control').hidden=s.mode!=='audio';document.querySelector('#audio-host-feed').value=s.audioHostFeed;
  document.querySelector('#wifi-control').hidden=!['network','settings'].includes(rootPage());document.querySelector('#wifi-scenario').value=!s.wifi.saved?'none':s.wifi.connected?'connected':'lost';
  document.querySelector('#join-controls').hidden=!['wifi','password','wifi-detail'].includes(s.page);document.querySelector('#join-outcome').value=s.joinOutcome;
  const storageNote=document.querySelector('#input-storage-note');storageNote.hidden=inputStorageAvailable;storageNote.textContent=t('storageUnavailable');
  const params=new URLSearchParams({page:s.page,lang:language,scenario:s.scenario});
  try{history.replaceState(null,'',`${location.pathname}?${params}`);}catch(_){/* Read-only file previews may reject URL changes. */}
}
function render() {
  touches.clear();drawingPointer=null;displayPointer=null;clearSort();
  const focus=document.activeElement?.closest('#essential-screen')?{action:document.activeElement.dataset.action,value:document.activeElement.dataset.value,inSheet:!!document.activeElement.closest('.sheet')}:null;
  const pageRenderers={support:supportPage,troubleshoot:troubleshootPage,'input-edit':inputEditPage,'key-picker':keyPickerPage,home,display:displayPage,audio:audioPage,camera:cameraPage,draw:drawPage,input:inputPage,network:networkPage,settings:settingsPage,language:languagePage,about:aboutPage,wifi:wifiPage,'wifi-detail':wifiDetailPage,password:passwordPage,maintenance:maintenancePage};
  const entering=lastRenderedPage!==s.page;
  const reducedMotion=matchMedia('(prefers-reduced-motion: reduce)').matches;
  screen.innerHTML=`<div class="ess-page-content${entering&&!reducedMotion?' is-entering':''}" data-navigation="${navigationDirection}">${(pageRenderers[s.page]||home)()}</div>`+dialog()+(s.switching?`<div class="switching-overlay" role="status">${instrument(s.switching,'switching-instrument',true)}<div class="ess-switch-progress"><i></i></div><h3>${t('switching',{mode:t(s.switching)})}</h3><p>${t('reconnecting')}</p></div>`:'');
  lastRenderedPage=s.page;
  const selection={platform:s.guideOS,camera:s.cameraTab,input:s.inputTab};
  for(const [key,selector,values] of [['platform','.sheet .ess-guide-platform',['mac','win']],['camera','.ess-camera .ess-segment',['real','sign']],['input','.input-tabs',['pad','keys']]]){
    const segment=screen.querySelector(selector);if(!segment)continue;
    segment.style.setProperty('--thumb-to',values.indexOf(selection[key]));
    segment.style.setProperty('--thumb-from',values.indexOf(renderedSelection[key]));
    if(!entering&&!reducedMotion&&selection[key]!==renderedSelection[key])segment.classList.add('is-sliding');
  }
  Object.assign(renderedSelection,selection);
  screen.classList.toggle('uses-vibe-wifi',['wifi','password','wifi-detail'].includes(s.page));
  screen.dataset.page=s.page;screen.dataset.mode=s.mode;screen.dataset.usb=s.usbEnabled?'on':'off';screen.lang=language==='zh'?'zh-CN':'en';screen.style.setProperty('--screen-luminance',Math.max(.5,s.brightness/80));
  if(s.modal||s.switching)for(const child of screen.children)if(!child.classList.contains('device-overlay')&&!child.classList.contains('switching-overlay'))child.inert=true;
  if(s.modal){const retained=focus?.inSheet?[...screen.querySelectorAll('.sheet [data-action]')].find(el=>el.dataset.action===focus.action&&el.dataset.value===focus.value):null;(retained||screen.querySelector('.sheet [data-action="cancel"]')||screen.querySelector('.sheet button'))?.focus({preventScroll:true});}
  else if(focus?.action)[...screen.querySelectorAll('[data-action]')].find(el=>el.dataset.action===focus.action&&el.dataset.value===focus.value)?.focus({preventScroll:true});
  updateChrome();
}
function updateBrightness(value) {
  s.brightness=Math.max(10,Math.min(100,Math.round(Number(value)/5)*5));
  const output=screen.querySelector('[data-brightness-output]'),slider=screen.querySelector('[data-brightness]');
  if(output)output.textContent=`${s.brightness}%`;
  if(slider){slider.value=s.brightness;slider.style.setProperty('--fill',`${(s.brightness-10)/.9}%`);}
  for(const el of screen.querySelectorAll('[data-action="brightness-step"]'))el.disabled=Number(el.dataset.value)<0?s.brightness<=10:s.brightness>=100;
  screen.style.setProperty('--screen-luminance',Math.max(.5,s.brightness/80));
}
function touchRipple(event) {
  if(!event.detail||event.target.closest('[disabled]')||matchMedia('(prefers-reduced-motion: reduce)').matches)return;
  const r=screen.getBoundingClientRect();
  if(event.clientX<r.left||event.clientX>r.right||event.clientY<r.top||event.clientY>r.bottom)return;
  const ripple=document.createElement('i');ripple.className='ess-touch-ripple';
  ripple.style.left=`${(event.clientX-r.left)*480/r.width}px`;ripple.style.top=`${(event.clientY-r.top)*480/r.height}px`;
  ripple.addEventListener('animationend',()=>ripple.remove(),{once:true});screen.append(ripple);
}
function setLanguage(value) { language=value;render();updateChrome(true); }
function updatePasswordField() {
  const input=screen.querySelector('[data-password]');if(!input)return;
  input.value=s.wifi.password;input.type=s.wifi.visible?'text':'password';
  const message=screen.querySelector('.ess-password-message');message.textContent=passwordMessage();message.classList.toggle('error',!!s.wifi.error);
  const joinButton=screen.querySelector('[data-action="join"]');joinButton.disabled=!passwordValid();joinButton.classList.toggle('is-ready',passwordValid());
}
function focusPassword() { const input=screen.querySelector('[data-password]');input?.focus({preventScroll:true});input?.setSelectionRange(s.wifi.password.length,s.wifi.password.length); }
function dispatch(action,value) {
  if(s.switching)return;
  if(s.modal&&!['back','cancel','confirm-switch','confirm-clear','confirm-forget','confirm-usb-off','confirm-vibe','forget','guide-platform','shortcut-layout','reconnect','retry-join','choose-another','confirm-discard-edit','input-troubleshoot'].includes(action))return;
  if(action==='back'){back();return;}
  if(action==='cancel'){closeModal();return;}
  if(action==='mode'){requestMode(value);return;}
  if(action==='confirm-switch'){switchMode(s.modal.target);return;}
  if(action==='display-help'){if(s.displayFeed==='driver')s.guideOS='win';else if(s.displayFeed==='permission')s.guideOS='mac';openModal('display');return;}
  if(action==='audio-help'){startHelp('audio');return;}
  if(action==='camera-help'){startHelp('camera');return;}
  if(action==='network-help'){startHelp('network');return;}
  if(action==='display-troubleshoot'){startHelp('display');return;}
  if(action==='input-troubleshoot'){startHelp('input');return;}
  if(action==='help-start'){startHelp(value);return;}
  if(action==='help-link'){helpLink(value);return;}
  if(action==='help-finish'){finishHelp();return;}
  if(action==='help-next'){if(s.help.step<2)s.help.step++;else s.help.outcome=true;render();return;}
  if(action==='help-other'){if(s.help?.origin==='support')s.history.pop();s.help=null;s.page='support';render();return;}
  if(action==='network-rates'){openModal('network-rates');return;}
  if(action==='edit-keys'){s.keyDraft=[...s.shortcutKeys];s.editMoved=null;navigate('input-edit');render();return;}
  if(action==='edit-key'){const slot=Number(value);if(!s.keyDraft||!Number.isInteger(slot)||slot<0||slot>8)return;s.editIndex=slot;s.editMoved=null;s.keyGroup=Object.keys(SHORTCUT_GROUPS).find(group=>SHORTCUT_GROUPS[group].includes(s.keyDraft[slot]));navigate('key-picker');render();return;}
  if(action==='key-category'){if(Object.hasOwn(SHORTCUT_GROUPS,value)){s.keyGroup=value;render();}return;}
  if(action==='pick-key'){if(!s.keyDraft||!SHORTCUT_ACTIONS.includes(value))return;s.keyDraft=selectShortcut(s.keyDraft,s.editIndex,value);s.editMoved=s.editIndex;s.page=s.history.pop()||'input-edit';render();screen.querySelector(`[data-action="edit-key"][data-value="${s.editIndex}"]`)?.focus({preventScroll:true});return;}
  if(action==='default-keys'){s.keyDraft=[...DEFAULT_SHORTCUTS];s.editMoved=null;render();return;}
  if(action==='save-keys'){if(s.keyDraft)leaveKeyEditor(true);return;}
  if(action==='confirm-discard-edit'){leaveKeyEditor();return;}
  if(action==='input-platform'){openModal('input-platform');return;}
  if(action==='shortcut-layout'){s.shortcutOS=value;s.feedback=null;persistInput();closeModal();return;}
  if(action==='reconnect'){startJoin(aps.find(ap=>ap.name===s.wifi.ssid),{saved:true});return;}
  if(action==='retry-join'){const modal=s.modal;startJoin(aps.find(ap=>ap.id===modal.target),{saved:modal.saved});return;}
  if(action==='choose-another'){s.modal=null;if(s.page==='wifi-detail')s.page=s.history.pop()||'wifi';if(s.page!=='wifi')navigate('wifi');scanWifi();return;}
  if(action==='support')navigate('support');
  else if(action==='settings')navigate('settings');
  else if(action==='about')navigate('about');
  else if(action==='language')navigate('language');
  else if(action==='language-pick'){setLanguage(value);return;}
  else if(action==='brightness-step'){updateBrightness(s.brightness+Number(value));return;}
  else if(action==='guide-platform')s.guideOS=value;
  else if(action==='mute-mic')s.micMuted=!s.micMuted;
  else if(action==='mute-speaker')s.spkMuted=!s.spkMuted;
  else if(action==='camera-tab')s.cameraTab=value;
  else if(action==='sign'){s.sign=value;if(value==='draw')navigate('draw');}
  else if(action==='undo-draw')s.drawing.pop();
  else if(action==='ink')s.ink=s.ink==='#f4f4ee'?'#ff7040':'#f4f4ee';
  else if(action==='clear-draw'){if(s.drawing.length)openModal('clear');return;}
  else if(action==='confirm-clear'){s.drawing=[];s.modal=null;}
  else if(action==='wifi'){navigate('wifi');scanWifi();return;}
  else if(action==='scan'){scanWifi();return;}
  else if(action==='wifi-detail'||action==='ap-info'){s.wifi.target=aps.find(ap=>ap.id===value)||aps.find(ap=>ap.name===s.wifi.ssid);navigate('wifi-detail');}
  else if(action==='ap'){
    const ap=aps.find(ap=>ap.id===value);if(!ap)return;
    if(s.wifi.saved&&s.wifi.ssid===ap.name){if(s.wifi.connected){s.wifi.target=ap;navigate('wifi-detail');render();}else startJoin(ap,{saved:true});return;}
    s.wifi.target=ap;s.wifi.password='';s.wifi.error=null;s.wifi.layer='lower';s.wifi.visible=false;
    if(ap.secure)navigate('password');else{startJoin(ap);return;}
  } else if(action==='type'){s.wifi.password=(s.wifi.password+value).slice(0,64);s.wifi.error=null;updatePasswordField();focusPassword();return;}
  else if(action==='erase'){s.wifi.password=s.wifi.password.slice(0,-1);s.wifi.error=null;updatePasswordField();focusPassword();return;}
  else if(action==='shift')s.wifi.layer=s.wifi.layer==='lower'?'upper':'lower';
  else if(action==='layer'){if(Object.hasOwn(layers,value))s.wifi.layer=value;}
  else if(action==='password-visibility'){s.wifi.visible=!s.wifi.visible;render();focusPassword();return;}
  else if(action==='join'){if(passwordValid())startJoin(s.wifi.target);return;}
  else if(action==='forget'){const parent=s.modal;openModal('forget',parent?{parent,focus:parent.focus}:{});return;}
  else if(action==='confirm-forget'){s.wifi.ssid='';s.wifi.saved=false;s.wifi.connected=false;s.wifi.password='';s.modal=null;if(s.page==='wifi-detail'){s.page=s.history.pop()||'wifi';}}
  else if(action==='usb-off'){openModal('usb-off');return;}
  else if(action==='confirm-usb-off'){s.usbEnabled=false;s.modal=null;}
  else if(action==='usb-on'){switchMode(s.mode);return;}
  else if(action==='vibe'){openModal('vibe');return;}
  else if(action==='confirm-vibe'){s.modal=null;s.usbEnabled=false;navigate('maintenance');}
  else if(action==='restart'){restart();return;}
  else if(action==='input-tab'){s.inputTab=value;s.feedback=null;persistInput();}
  else if(action==='key'&&connected()&&s.shortcutKeys.includes(value))s.feedback={key:value,sentAt:performance.now()};
  else if(action==='mouse'&&connected())s.feedback=value==='left'?'leftSent':'rightSent';
  render();
  const afterConfirm={'confirm-clear':'[data-action="back"]','confirm-forget':'[data-action="ap"]','confirm-usb-off':'[data-action="usb-on"]','confirm-vibe':'[data-action="restart"]'}[action];
  if(afterConfirm)screen.querySelector(afterConfirm)?.focus({preventScroll:true});
  if(['shift','layer'].includes(action)||action==='ap'&&s.page==='password')focusPassword();
}

document.addEventListener('click',event=>{
  const el=event.target.closest('button,[data-dismiss]');if(!el)return;
  if(el.dataset.language){setLanguage(el.dataset.language);return;}
  if(el.dataset.previewPage){previewPage(el.dataset.previewPage);return;}
  if(el.dataset.command==='reset'){cancelAll();s=initial();render();return;}
  if(el.dataset.command==='back'){back();return;}
  if(el.hasAttribute('data-dismiss')&&event.target===el){closeModal();return;}
  if(el.dataset.action==='edit-key'&&event.detail>0&&performance.now()<suppressEditClickUntil)return;
  if(el.dataset.action){const page=s.page;dispatch(el.dataset.action,el.dataset.value);if(page===s.page&&!s.modal&&!s.switching)touchRipple(event);}
});
document.querySelector('#usb-scenario').addEventListener('change',event=>{cancelAll();s.scenario=event.target.value;s.modal=null;if(displayLive())showDisplayHint();render();});
document.querySelector('#display-feed').addEventListener('change',event=>{s.displayFeed=event.target.value;if(displayLive())showDisplayHint();render();});
document.querySelector('#camera-module').addEventListener('change',event=>{s.cameraModule=event.target.value==='present';render();});
document.querySelector('#camera-host-feed').addEventListener('change',event=>{s.cameraHostFeed=event.target.value;render();});
document.querySelector('#audio-host-feed').addEventListener('change',event=>{s.audioHostFeed=event.target.value;render();});
document.querySelector('#wifi-scenario').addEventListener('change',event=>{cancelJob('join');s.wifi.status='idle';s.wifi.saved=event.target.value!=='none';s.wifi.connected=event.target.value==='connected';if(!s.wifi.ssid)s.wifi.ssid='Mosaico Lab';render();});
document.querySelector('#join-outcome').addEventListener('change',event=>{s.joinOutcome=event.target.value;});
screen.addEventListener('animationend',event=>{
  if(event.animationName==='ess-page-in')event.target.classList.remove('is-entering','is-changing');
  if(event.animationName==='ess-thumb')event.target.classList.remove('is-sliding');
});
screen.addEventListener('input',event=>{if(event.target.matches('[data-brightness]')){updateBrightness(event.target.value);return;}if(event.target.matches('[data-password]')){s.wifi.password=event.target.value.replace(/[^\x20-\x7e]/g,'').slice(0,64);s.wifi.error=null;updatePasswordField();}});
document.addEventListener('keydown',event=>{
  const typing=event.target.matches('input,textarea,select');
  if(event.target.matches('[data-password]')&&event.key==='Enter'){event.preventDefault();dispatch('join');return;}
  if(!typing&&!event.ctrlKey&&!event.metaKey&&!event.altKey&&(event.key.toLowerCase()==='a'||event.key==='Escape'&&s.modal)){event.preventDefault();back();}
  if(event.key==='Tab'&&s.modal){const buttons=[...screen.querySelectorAll('.sheet button:not([disabled])')];if(!buttons.length)return;if(event.shiftKey&&document.activeElement===buttons[0]){event.preventDefault();buttons.at(-1).focus();}else if(!event.shiftKey&&document.activeElement===buttons.at(-1)){event.preventDefault();buttons[0].focus();}}
});

function localPoint(element,event,width,height) { const r=element.getBoundingClientRect();return [Math.max(0,Math.min(width,(event.clientX-r.x)*width/r.width)),Math.max(0,Math.min(height,(event.clientY-r.y)*height/r.height))]; }
function movePad(element,event) { const r=element.getBoundingClientRect(),scale=screen.getBoundingClientRect().width/480,dot=element.querySelector('.pad-contact');dot.style.left=`${(event.clientX-r.x)/scale}px`;dot.style.top=`${(event.clientY-r.y)/scale}px`;dot.classList.add('visible');element.classList.add('is-tracking'); }
function moveDisplay(event) { const point=localPoint(screen,event,480,480),cursor=screen.querySelector('.ess-display-cursor');if(cursor){cursor.style.left=`${point[0]}px`;cursor.style.top=`${point[1]}px`;} }
function clearSort() {
  sortPointer?.ghost?.remove();
  screen.querySelectorAll('.is-drag-source,.is-drop-target').forEach(el=>el.classList.remove('is-drag-source','is-drop-target'));
  sortPointer=null;
}
function moveSort(event) {
  const drag=sortPointer;if(!drag||drag.id!==event.pointerId)return;
  if(!drag.dragging&&Math.hypot(event.clientX-drag.x,event.clientY-drag.y)<10)return;
  const scale=screen.getBoundingClientRect().width/480;
  if(!drag.dragging){
    drag.dragging=true;drag.element.classList.add('is-drag-source');
    const r=drag.element.getBoundingClientRect(),ghost=document.createElement('div');
    ghost.className='ess-sort-ghost';ghost.innerHTML=drag.element.innerHTML;ghost.setAttribute('aria-hidden','true');
    ghost.style.width=`${r.width/scale}px`;ghost.style.height=`${r.height/scale}px`;
    drag.offsetX=(drag.x-r.x)/scale;drag.offsetY=(drag.y-r.y)/scale;drag.ghost=ghost;screen.append(ghost);
  }
  const r=screen.getBoundingClientRect();
  drag.ghost.style.left=`${(event.clientX-r.x)/scale-drag.offsetX}px`;
  drag.ghost.style.top=`${(event.clientY-r.y)/scale-drag.offsetY}px`;
  drag.target=null;
  for(const cell of screen.querySelectorAll('.ess-edit-key')){
    const box=cell.getBoundingClientRect(),hit=event.clientX>=box.left&&event.clientX<=box.right&&event.clientY>=box.top&&event.clientY<=box.bottom;
    cell.classList.toggle('is-drop-target',hit);if(hit)drag.target=Number(cell.dataset.value);
  }
}
screen.addEventListener('pointerdown',event=>{
  if(s.modal||s.switching)return;
  const edit=event.target.closest('.ess-edit-key');
  if(edit){if(sortPointer)return;suppressEditClickUntil=0;edit.focus({preventScroll:true});edit.setPointerCapture(event.pointerId);sortPointer={id:event.pointerId,element:edit,slot:Number(edit.dataset.value),target:null,x:event.clientX,y:event.clientY,dragging:false};return;}
  const key=event.target.closest('.macro-key,.mouse-button');if(key&&!key.disabled)key.classList.add('is-pressed');
  const canvas=event.target.closest('[data-draw]');
  if(canvas){event.preventDefault();if(drawingPointer)return;canvas.focus({preventScroll:true});canvas.setPointerCapture(event.pointerId);canvas.querySelector('.ess-draw-placeholder')?.remove();const point=localPoint(canvas,event,640,480),path={color:s.ink,points:[point,[point[0]+.01,point[1]+.01]]};s.drawing.push(path);drawingPointer={id:event.pointerId,element:canvas,path};const line=document.createElementNS('http://www.w3.org/2000/svg','polyline');for(const [k,v]of Object.entries({points:path.points.map(p=>p.join(',')).join(' '),stroke:path.color,'stroke-width':'7',fill:'none','stroke-linecap':'round','stroke-linejoin':'round'}))line.setAttribute(k,v);canvas.append(line);return;}
  const display=event.target.closest('[data-display]');if(display){event.preventDefault();display.focus({preventScroll:true});display.setPointerCapture(event.pointerId);displayPointer=event.pointerId;moveDisplay(event);return;}
  const pad=event.target.closest('[data-pad]');if(pad&&connected()){event.preventDefault();pad.focus({preventScroll:true});pad.setPointerCapture(event.pointerId);touches.set(event.pointerId,{kind:'pad',element:pad,x:event.clientX,y:event.clientY,moved:false});const contacts=[...touches.values()].filter(touch=>touch.kind==='pad');if(contacts.length>1)for(const touch of contacts)touch.multi=true;movePad(pad,event);return;}
  const sign=event.target.closest('[data-sign-swipe]');if(sign){const r=screen.getBoundingClientRect();if((event.clientX-r.x)*480/r.width>=24){sign.setPointerCapture(event.pointerId);touches.set(event.pointerId,{kind:'sign',element:sign,x:event.clientX,y:event.clientY});return;}}
  if(!key&&!event.target.closest('button')&&s.page!=='home'){
    const r=screen.getBoundingClientRect();if((event.clientX-r.x)*480/r.width<24){screen.setPointerCapture(event.pointerId);touches.set(event.pointerId,{kind:'back',element:screen,x:event.clientX,y:event.clientY});}
  }
});
document.addEventListener('pointermove',event=>{
  if(sortPointer?.id===event.pointerId){moveSort(event);return;}
  if(drawingPointer?.id===event.pointerId){const {element,path}=drawingPointer;path.points.push(localPoint(element,event,640,480));element.lastElementChild?.setAttribute('points',path.points.map(p=>p.join(',')).join(' '));return;}
  if(displayPointer===event.pointerId){moveDisplay(event);return;}
  const touch=touches.get(event.pointerId);if(touch?.kind==='pad'){movePad(touch.element,event);if(Math.hypot(event.clientX-touch.x,event.clientY-touch.y)>6)touch.moved=true;screen.querySelector('.input-feedback>span').textContent=t('moved');}
});
function endPointer(event,cancelled=false) {
  if(sortPointer?.id===event.pointerId){
    const drag=sortPointer;clearSort();
    if(drag.dragging){
      suppressEditClickUntil=performance.now()+350;
      if(!cancelled&&drag.target!==null&&s.page==='input-edit'&&s.keyDraft){s.keyDraft=moveShortcut(s.keyDraft,drag.slot,drag.target);s.editMoved=drag.target;announce(t('orderChanged'));}
      render();if(!cancelled&&drag.target!==null)screen.querySelector(`[data-action="edit-key"][data-value="${drag.target}"]`)?.focus({preventScroll:true});
    }
    return;
  }
  screen.querySelectorAll('.is-pressed').forEach(el=>el.classList.remove('is-pressed'));
  if(drawingPointer?.id===event.pointerId){drawingPointer=null;render();return;}
  if(displayPointer===event.pointerId){displayPointer=null;return;}
  const touch=touches.get(event.pointerId);if(!touch)return;touches.delete(event.pointerId);
  if(touch.kind==='pad'){touch.element.querySelector('.pad-contact')?.classList.remove('visible');if(!cancelled)s.feedback=touch.moved?touch.multi?'scrolled':'padReady':touch.multi?'rightSent':'clicked';if(!touches.size)render();}
  else if(!cancelled){const scale=screen.getBoundingClientRect().width/480,dx=(event.clientX-touch.x)/scale,dy=(event.clientY-touch.y)/scale;if(touch.kind==='sign'){if(Math.abs(dx)>60&&Math.abs(dy)<70){const presets=['clock','air','away','draw'];s.sign=presets[(presets.indexOf(s.sign)+(dx<0?1:3))%4];screen.dataset.signDirection=dx<0?'next':'previous';render();screen.querySelector('.ess-sign-picture')?.classList.add('is-changing');}}else if(dx>65&&Math.abs(dy)<70)back();}
}
document.addEventListener('pointerup',event=>endPointer(event));document.addEventListener('pointercancel',event=>endPointer(event,true));
screen.addEventListener('wheel',event=>{if(!event.target.closest('[data-pad]')||!connected())return;event.preventDefault();s.feedback='scrolled';screen.querySelector('.input-feedback>span').textContent=t('scrolled');screen.querySelector('.input-feedback').classList.add('has-feedback');},{passive:false});
window.addEventListener('blur',()=>{touches.clear();drawingPointer=null;displayPointer=null;clearSort();screen.querySelectorAll('.is-pressed,.pad-contact.visible,.is-tracking').forEach(el=>el.classList.remove('is-pressed','visible','is-tracking'));});

const initialPage=query.get('page');
if(pages.includes(initialPage)){s.page=initialPage;if(modes.includes(initialPage))s.mode=initialPage;}
else if(initialPage==='draw'){s.mode='camera';s.page='draw';s.cameraTab='sign';s.sign='draw';s.history=['home','camera'];}
else if(initialPage==='support'||initialPage==='troubleshoot'){s.page='support';s.history=['home','settings'];}
else if(['input-edit','key-picker'].includes(initialPage)){s.page='input';s.mode='input';}
else if(['about','language'].includes(initialPage)){s.page=initialPage;s.history=['home','settings'];}
else if(initialPage==='wifi'||initialPage==='wifi-detail'){s.page='wifi';s.history=['home','settings'];}
else if(initialPage==='password'){s.page='password';s.wifi.target=aps[1];s.history=['home','settings','wifi'];}
else if(initialPage==='keys'){s.page='input';s.mode='input';s.inputTab='keys';}
render();updateChrome(true);
new ResizeObserver(entries=>{for(const entry of entries){const width=entry.contentRect.width;if(width>0){entry.target.style.height=`${width}px`;screen.style.setProperty('--scale',width/480);}}}).observe(screen.parentElement);
document.fonts.ready.then(()=>{document.body.dataset.ready='true';});
