/* Symptom guides are manual instructions, not automatic diagnostic results. */
const text = (zh,en) => ({zh,en});
export const HELP_TOPICS = Object.freeze([
  {id:'usb', icon:'usb', label:'symptomUsb', mode:null, advice:text('换一根数据线和一个 USB 端口重试，并记录设备版本。','Try another data cable and USB port. Note the device version if the issue continues.'), steps:[
    {title:text('检查数据线与端口','Check the cable'),body:text('使用支持数据传输的 USB-C 线，直接接到电脑的高速 USB 端口。','Use a USB-C data cable and a High Speed USB port directly on the computer.')},
    {title:text('确认 USB 没有暂停','Check USB pause'),body:text('在设备维护页查看 USB 状态。若已暂停，选择恢复 USB。','Check USB in Device info. If paused, choose Resume USB.'),action:'device',actionLabel:'goDevice'},
    {title:text('让电脑重新识别','Reconnect the device'),body:text('重新插接一次，并在电脑查看设备是否出现。仍没有时换线或换端口。','Reconnect once, then check the computer device list. Try another cable or port if needed.')}
  ]},
  {id:'display',icon:'display',label:'symptomDisplay',mode:'display',advice:text('检查电脑显示程序的状态；权限需在电脑端确认。','Check the computer display app. Permissions must be confirmed on the computer.'),steps:[
    {title:text('打开电脑显示程序','Open the display app'),body:text('Mac 使用 PORT Display；Windows 需要安装并启用 IDD 显示驱动。','Use PORT Display on Mac, or install and enable the IDD driver on Windows.'),action:'display-guide',actionLabel:'connectionGuide'},
    {title:text('检查电脑权限','Check permissions'),body:text('Mac 允许录屏，触摸控制还需辅助功能；Windows 在显示设置中启用 ESP-Mosaico Display。','Allow Mac screen recording and Accessibility for touch. On Windows, enable ESP-Mosaico Display in display settings.')},
    {title:text('检查 USB 与程序','Check USB and the app'),body:text('保持电脑显示程序运行，确认使用数据线。可重新打开电脑端程序再试。','Keep the display app open and use a data cable. Reopen the computer app if needed.'),action:'usb-guide',actionLabel:'usbHelp'}
  ]},
  {id:'camera',icon:'camera',label:'symptomCamera',mode:'camera',advice:text('检查电脑端相机应用的提示，并记录使用的系统与摄像头来源。','Note the camera app error, computer system and selected camera source.'),steps:[
    {title:text('先看本机预览','Check the local preview'),body:text('实拍检查左侧摄像头模块；没有模块时也可预览信号牌。','Check the module in the left slot. The sign preview also works without a camera module.'),action:'camera-controls',actionLabel:'goControls'},
    {title:text('选对电脑端来源','Choose the host feed'),body:text('实拍选 ESP-Mosaico Camera，信号牌选 ESP-Mosaico Sign。设备页签只切换本机预览。','Choose ESP-Mosaico Camera or ESP-Mosaico Sign on the computer. Device tabs change only the local preview.')},
    {title:text('检查权限与兼容性','Check camera access'),body:text('允许电脑应用访问相机。macOS 只支持实拍；信号牌需 Windows 或 Linux。','Allow camera access in the computer app. macOS supports the real camera; Sign needs Windows or Linux.')}
  ]},
  {id:'audio',icon:'audio',label:'symptomAudio',mode:'audio',advice:text('在电脑用另一个播放或录音应用试一次，并查看输入输出是否选中 ESP-Mosaico Audio。','Try another playback or recording app and confirm that its input/output is ESP-Mosaico Audio.'),steps:[
    {title:text('选对电脑输入输出','Select ESP-Mosaico Audio'),body:text('电脑的声音设置中选择 ESP-Mosaico Audio。播放与麦克风采集由电脑应用分别启动。','Select ESP-Mosaico Audio in sound settings. Apps start playback and microphone capture separately.'),action:'audio-controls',actionLabel:'goControls'},
    {title:text('检查设备静音','Check local mute'),body:text('查看麦克风与扬声器是否静音。未在使用表示电脑应用还没有调用该通道。','Check both mute controls. Not in use means the computer has not started that audio channel.'),action:'audio-controls',actionLabel:'goControls'},
    {title:text('检查电脑音量与权限','Check volume and access'),body:text('音量在电脑端调整。录音应用需获得麦克风权限，并在目标应用中选对设备。','Adjust volume on the computer. Allow microphone access and select ESP-Mosaico Audio in the recording app.'),action:'audio-details',actionLabel:'audioDetails'}
  ]},
  {id:'input',icon:'input',label:'symptomInput',mode:'input',advice:text('换一个普通输入框或应用再试；若指针也无反应，继续检查 USB 连接。','Try another app or text field. If the pointer also fails, check the USB connection.'),steps:[
    {title:text('先试触控板','Try the trackpad'),body:text('在触控板移动指针。完全没有反应时，先检查 USB 是否被电脑识别。','Move on the trackpad. If nothing responds, first check whether the computer sees the USB device.'),action:'input-controls',actionLabel:'goControls'},
    {title:text('核对快捷键布局','Check shortcut layout'),body:text('Mac 使用 ⌘，Windows 使用 Ctrl。布局只影响键鼠快捷键。','Mac uses Command; Windows uses Ctrl. This choice only changes input shortcuts.'),action:'input-layout',actionLabel:'chooseLayout'},
    {title:text('让目标窗口在前台','Focus the target app'),body:text('先点击目标窗口。按键发送给电脑当前应用，部分组合可能被系统拦截。','Click the target window first. Keys go to the active app; some combinations may be intercepted.')}
  ]},
  {id:'network',icon:'network',label:'symptomNetwork',mode:'network',advice:text('查看电脑获得的地址及路由器状态。设备流量不能单独证明外网可达。','Check the computer IP and router status. Device traffic alone does not confirm internet access.'),steps:[
    {title:text('先检查 Wi-Fi','Check Wi-Fi first'),body:text('设备须先连上无线网络。只显示 2.4 GHz 网络；已保存的网络可直接重连。','Connect the device to Wi-Fi. Only 2.4 GHz networks appear; saved networks can reconnect directly.'),action:'wifi',actionLabel:'goWifi'},
    {title:text('启用电脑上的网卡','Enable the host adapter'),body:text('电脑中启用 ESP-Mosaico Network，并设为自动获取 IP。设备连上 Wi-Fi 不等于电脑已经联网。','Enable ESP-Mosaico Network and automatic IP on the computer. Device Wi-Fi alone is not a host connection.')},
    {title:text('区分局域网与外网','Check the wider network'),body:text('电脑有地址仍不能上网时，检查路由器或网页认证；外网状态需在电脑确认。','If the computer has an IP but no internet, check the router or captive portal on the computer.')}
  ]}
]);
