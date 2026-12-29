# libcallback

iCamera_appの起動時にLD_PRELOADで読み込ませることでdynamic linkされる前にlibcallbackのhook関数が読み込まれlinkされる。

これによって内部で使用しているlibararyの関数を置き換えることができるが、libararyに出ていない関数は置き換えられないのでできることに限界はある。



### access.c

##### hook point

```C
libc : int access(const char *path, int mode)
```

libimp.soのIMP_Encoder_GetStreamは1フレーム毎にデバッグ用のファイル/mnt/mountdir/dump.bsの有無を調べる。/mntにはNASをmountしているため、約1秒毎にNASへの問い合わせになり、映像のthreadが返事を待つ。WiFiが弱いと待ち時間がエンコーダーのバッファの分を超えて、次のフレームがエンコードされずに抜ける。

このファイルだけはNASに問い合わせずに、無い(ENOENT)と返す。



### command.c

コマンドを受け付けるためのIF。

port 4000でlocalhostのみに限定してsocketで通信を待ち受けている。

各種コマンドを解釈後、それぞれのコマンド処理を呼び出し、応答を返す。



### alarm_config.c

##### commandIF

```
usage : alarmConfig <alarmType> alarmInterval [<interval>]
```

WyzeCamのみ有効。

alarmType(0~14) 毎のalarmIntervalの設定値を設定／取得する。

引数が無い場合は現在の設定値を返す。

intervalに30秒未満は設定できない、defaultが300秒なので30~300の範囲での設定が可能。

##### hook point

```c
/system/lib/libc.so.0 : void *memset(void *s, int c, size_t n)
```

alarmConfigのテーブルアドレスを取得するため、テーブル初期化しているところをhook。



### alarm_interval.c

##### commandIF

```
usage : alarm [<interval>]
```

user_configのalarmIntervalの設定値を設定／取得する。

引数が無い場合は現在の設定値を返す。

intervalに30秒未満は設定できない、defaultが300秒なので30~300の範囲での設定が可能。



### audio_callback.c

##### commandIF

```
audio [<ch>] [on|off]
```

audio chのALSA loopbackへの出力の制御。

引数が無い場合は現在の設定値を返す。



##### hook point

```c
/system/lib/liblocalsdk.so : int local_sdk_audio_set_pcm_frame_callback(int ch, void *callback)
```

audioのPCMデータを横取りするため、callback設定関数で設定されるcallback関数を置き換える処理。

置き換えたcallback関数でALSA loopbackデバイスにデータを横流しして、iCamera_appの本来のcallbackに戻る処理をする。



### audio_control.c

##### commandIF

```
audio hpf [on|off]
audio agc [<gainLevel> <maxGain>]
audio ns [off|<level 0-3>]
audio aec [on|off]
audio vol [<volume -30-120>]
audio gain [<gain 0-31>]
audio alc [<alc 0-7>]
```

各種soundの設定。

基本的には引数をつけなければ現在の設定値を返す。

パラメータの意味するところはよくわからないものもある。

audio hpfはHighPassFilterのon/off。

audio agcはAutoGainControlの設定。

audio nsはNoiseSuppressionの設定。

audio aecはエコーキャンセルのon/off。

audio volはボリューム設定。

audio gainは入力ゲイン調整の設定。

audio alcはよくわからない。



### audio_play.c

```
aplay <wav file> [<volume -30-120:default 40>]
```

指定されたwavファイルをスピーカーから再生する。

wavファイルは8Ksampleのデータのみ対応。



### curl.c

#####  commandIF

```
curl debug [on|off]
curl upload [disable|enable]
```

iCamera_appがサーバーにalarm videoをpostするのを制御する。

引数が無い場合は現在の設定値を返す。

curl debugはiCamera_appがcurlで通信している内容を表示する機能のon/offの設定。

curl uploadはiCamera_appがalarm videoをuploadする事を許可するかどうかの設定。

##### hook point

```C
/thirdlib/libcurl.so : CURLcode curl_easy_perform(struct SessionHandle *data)
```

動体検知の周期を短縮した時にサーバーに頻繁にuploadしないように５分間以内の場合の棄却処理。

サーバーへの検知動画のuploadを停止した場合の棄却処理を行う。

サーバーへの検知の通知が失敗した場合（インターネットに接続できない場合など）も、同じ応答を返してalarm_recordへの記録を続ける。

棄却処理は単純に捨ててしまうとエラーになってしまうため、それらしい応答を返してうまく処理する必要がある。



### freopen.c

##### hook point

```c
/lib/libc.so.0 : FILE *freopen(const char *pathname, const char *mode, FILE *stream)
```

stdoutの情報からhookを掛けるため、iCamera_appがstdoutの出力を止める処理をしているところを回避。



### getaddrinfo.c

##### hook point

```C
libc : int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
```

iCamera_appはwww.google.comとdevice-api.atomtech.co.jpの名前解決でネットワークの状態を判定し、両方とも失敗するとofflineにする。offlineの間はalarm_event_handleが検知を捨てるため、ルーターのインターネットを止めているとalarm_recordに記録されない（#142）。

この2つの名前が解決できない時は127.0.0.1を返す。判定はonlineのままになり、クラウドへの接続はすぐに失敗するので、curl.cが検知の通知に応答して記録を続ける。

netserv_get_ip_by_domainはgetaddrinfoに25秒より長くかかって失敗するとtimeoutにする。DNSサーバーが応答しない時(ルーターで外部へのDNSを止めている時など)はgetaddrinfoが2台分で約30秒かかるので、この2つの名前は別のthreadで名前解決して最大5秒待ち、答えが無ければ127.0.0.1を返す。待つのをやめたthreadは終わった時に自分で結果を解放する。

### gmtime_r.c

##### hook point

```C
/lib/libc.so.0 : struct tm *gmtime_r(const time_t *timep, struct tm *result)
```

AtomCamSwingでカメラを動かすと動体検知が反応するため、動かしている間は存在しない曜日を返すことでAIプロセスを無効にする。

ここはiCamera_appの実装に依存しているので、コードが変わると効かなくなる可能性がある。



### get_jpeg.c

#####  commandIF

```
skipRecJpeg [on|off]
```

/media/mmc/record/以下の連続録画の記録時にjpegも一緒に記録されるが、不要な時にonにすることで記録されなくなる。

##### hook point

```C
/thirdlib/liblocalsdk.so : int local_sdk_video_get_jpeg(int ch, char *path)
```

skipRecJpegがonの場合、指定chの静止画をjpegとして記録する時にpathを比較して/media/mmc/record/以下の場合は無視する。




### jpeg.c

#####  commandIF

```
jpeg [<ch:default 0>] [-n]
```

指定されたvideo chのjpegデータを返す。

-nを指定しない場合、httpのres headerをつけて返す。

-nを指定した場合、生のjpegデータを返す。



### mmc_format.c

##### hook point

```C
/system/lib/liblocalsdk.so : int local_sdk_device_mmc_format()	
```

SD-Cardをformatしないように何もせずに戻る。



### mmc_mount.c

##### hook point

```C
/system/lib/liblocalsdk.so : int local_sdk_device_open(int id, char *buf)
```

既にtoolsでmountされているのにiCamera_appがSD-Cardを二重にmountしてきてFileSystemがおかしくなるので、/media/mmcをmountさせないようにする。



### motor.c

##### commandIF

```
move [<pan 0-355> <tilt 0-180>] [<speed 0-9:default 9>] [<priority 0-3:default 2>]
```

AtomCamSwingでpan/tiltの向きを変更／取得する。

引数が無い場合は現在の位置とhflip, vflipを返す。

pan, tiltを指定した場合、その方向まで向きを変える。

移動している間は次の移動コマンドはエラーになる。

移動し終わるとpan, tilt, flip, vflipの値を返す。

```
relmove <dpan> <dtilt> [<speed 1-9:default 9>] [<priority 0-3:default 2>]
```

AtomCamSwingでpan/tiltを現在位置からの相対角度(度)で動かす。dpan, dtiltは画像上で右/上が正で、hflip/vflipは内部で補正する。

内部では`local_sdk_motor_move_rel_angle`(角度をステップに変換して`move_rel_step`を呼ぶ)を使う。範囲は|dpan|<=355, |dtilt|<=180。

moveと同様に移動中は次のコマンドはエラーになり(優先度が高い場合は移動中のものをキャンセル)、移動し終わると位置とflipの値を`move`と同じ形式で返す。

```
contmove <h 0-2> <v 0-2> [<speed 1-9:default 9>] [<priority 0-3:default 2>]
contstop
ptzstatus
```

AtomCamSwingでpan/tiltを止めるまで動かし続ける(SDKの`local_sdk_motor_move`/`local_sdk_motor_stop`)。h, vはSDKの生の方向コマンドで、0は動かさない、1と2は互いに逆向き。どちらがどの向きかは設置(flip)で変わる。すぐに`ok`を返す。`contmove`の動作中にもう一度送ると、新しい向きに切り替わる。移動範囲の端の30度手前まで来たとき、または最後の`contmove`から6秒たっても`contstop`が来ないときは自動的に止まる。

`contstop`は`contmove`の動作だけを止める。アプリ自身の動作や`move`/`relmove`の動作中は何もせずに`ok`を返す(割り込むとSDKが元の動作のcallbackを呼ばずに捨て、アプリの動体検知が一時停止のままになるため)。

`ptzstatus`は`pan,tilt,0,moving`を1行で返す(整数に丸め、flipは`move`と同様に補正)。movingは`move`/`relmove`/`contmove`のどれかが動作中なら1。ONVIFのGetStatus用。



### mp4write.c

##### commandIF

```
mp4write [sd|ram sd|ram]
```

record、alarmのvideoの一時書き込み場所をSD-CardにするかRAMDiskにするかを指定する。

defaultはRAMDisk。

引数のない場合は現在の設定値を返す。

1番めの引数はrecord(１分ごとの定期的なvideo)についての設定。

2番目の引数はalarm(動体検知でのvideo)についての設定。

##### hook point

```C
/system/lib/libmp4rw.so : int mp4write_start_handler(void *handler, char *file, struct Mp4StartConfig *config)
/lib/libc.so.0 : int snprintf(char *str, size_t size, const char *format, ...)
```

alarmかrecordのファイルを/tmp/のRAMDiskに作成してからSD-Cardに移動するのがiCamera_appの標準動作。

これを直接SD-Cardの/media/mmc/tmp/に記録して、同じファイルシステム内で移動するこで負荷を低減させる処理。

/media/mmc/tmpがなければ録画の開始時に作り直す。

snprintfはWyzeCamではmp4write_start_handler実行後に再度pathが設定されてremoveされなくなるため、設定をさせないための処理。



### person_detect.c

##### commandIF

```
personDet [on|off]
```

カメラの人物検知をoff(停止)/on(通常)にする。結果は`<on|off> <running|stopped|not started>`で、1語目は設定、2語目は実際のIVSチャンネルの状態(running = 動作中、stopped = 設定またはアプリで停止中、not started = アプリがまだ開始していない)。引数が無い場合は現在の状態を返す。人物検知のチャンネルが無い(作られる前、または人物検知の無い機種)ときは`error : not hooked`を返す。起動時はhack.iniの`PERSONDET_DISABLE=on`で停止する。
設定はアプリの次のIMP_IVS_PollingResultで反映される(動作中は次の検知結果まで、停止中は最大500ms)。

##### hook point

```c
/system/lib/libperson_tracker_inf.so : void *Person_TrackerInterfaceInit(void *param)
/system/lib/libimp.so : int IMP_IVS_CreateChn(int chn, void *handler)
/system/lib/libimp.so : int IMP_IVS_DestroyChn(int chn)
/system/lib/libimp.so : int IMP_IVS_StartRecvPic(int chn)
/system/lib/libimp.so : int IMP_IVS_StopRecvPic(int chn)
/system/lib/libimp.so : int IMP_IVS_PollingResult(int chn, int timeout)
/system/lib/libimp.so : int IMP_IVS_GetResult(int chn, void **result)
/system/lib/libimp.so : int IMP_IVS_ReleaseResult(int chn, void *result)
```

AtomSwingのiCamera_app(persondet/algo_ivs_persondet.c)は、Person_TrackerInterfaceInitで作ったIVSのhandlerをIMP_IVS_CreateChn/RegisterChnでframe sourceにつなぎ、video_alarm_thread(SDK-ALARM)がIMP_IVS_StartRecvPicで開始して、IMP_IVS_PollingResult(timeout 5000ms)/GetResult/ReleaseResultで結果を読む。
このアルゴリズムは起動時の表で常に有効になっていて、アプリで動体検知、人物検知(PeopertySwitch)、追尾(TrackSwitch)をoffにしても動き続け、スレッド`IVS(5)-ivs_proc`がCPUの17〜19%を使う(4.37.1.166相当のファームウェアで確認)。
動体検知のイベントとモーションタグの枠(local_sdk_video_osd_update_rect)もこの結果から作られ、通常の動体検知(algo[0])は開始されない(4.37.1.182、追尾onで確認)。このためoff(停止)の間は動体検知、枠、waitMotionも動かない。
PeopertySwitch/PetsSwitchは検知結果の使い方(クラウド通知のタグと人/ペット分類)を決めるだけで、このIVSの処理は止まらない。

人物検知のチャンネルはPerson_TrackerInterfaceInitが返したhandlerで見分けるので、ほかのIVSのチャンネルには触らない。IMP_IVS_DestroyChnされたとき、または同じ番号のチャンネルが別のhandlerで作られたときは対象から外す。
停止中(設定がoffで、アプリがチャンネルを開始している間)は実際のチャンネルを動かさず、PollingResultは500msごとに成功を返し(timeoutがそれより短いときはtimeoutのエラー)、GetResultは件数0の空の結果を返す。これはアプリが「誰もいない」ときに通る処理と同じなので、video_alarm_threadの状態遷移はエラーにならずに続く。それ以外(設定がon、アプリが停止した後、開始の失敗)はすべて実際の関数に渡す。
実際のIMP_IVS_StartRecvPic/StopRecvPicはアプリのIVSの呼び出し(StartRecvPic、StopRecvPic、PollingResult)の中だけで呼び、commandのスレッドからは呼ばない。そのため結果を待っているPollingResultの下でチャンネルが止まることはない。PollingResultごとに本物か空の結果かを記録し、続くGetResultは同じ方を使う。

`motionSkip`の値は人物検知の間引きにも使う。Person_TrackerInterfaceInitが返したhandler(IMPIVSInterface)のprocessAsyncを包み、n枚に1枚だけ元の関数に渡す。libimpのivs_processing(スレッド`IVS(5)-ivs_proc`)はprocessAsyncの戻り値が0なら結果あり、正なら結果なしで次のフレームへ進み、負ならスレッドを終了する。フレームの解放はprocessAsyncの担当なので、捨てるフレームはIMP_IVS_ReleaseData(frame->virAddr)で解放して1を返す。
libimpは処理中に来たフレームを元々捨てていて、間引かなくても30fpsのうち約18回/秒しか処理しない。間引くと次のフレームを早く受け取れるので、1/2で約11回/秒、1/3で約8回/秒、1/4で約6回/秒になる。スレッドのCPU使用率は27%から17%、12%、10%に下がる(4.37.1.182で確認)。

### motion_skip.c

##### commandIF

```
motionSkip [1-4]
```

動体検知に渡すフレームをn枚に1枚に間引く。引数が無い場合は現在の値を返す。起動時はhack.iniのMOTION_FRAME_SKIPを使う。
AtomSwingの動体検知は人物検知の結果を使うので、同じ値で人物検知に渡すフレームも間引く(person_detect.c)。

##### hook point

```c
/system/lib/liblocalsdk.so : int local_sdk_video_set_yuv_frame_callback(int ch, int (*callback)(void *frame))
```

iCamera_app(videoalarmfunc.c)はvideo_alarm_initでch1(640x360)のYUVフレームのcallback(motion_yuv_frame_handle_cb)を登録する。callbackはYの230400byteを動体検知のバッファにコピーしてフレーム数を数え、video_alarm_thread(SDK-ALARM)は40msごとに待って新しいフレームが3枚になると、hl_motion_get_algo_result(PANG-MOTION)で全画素のViBe背景差分を計算する。28fpsでは1秒に約8回になり、ATOM Cam V3CではCPUの約1/4を使う。

ch1のcallbackを包んで、n枚に1枚だけ元のcallbackに渡す。liblocalsdkはchごとにcallbackのリストを持ち、iCamera_appはクラウドに接続するとch1に別のcallbackを追加するので、包むのは起動時に最初に登録されるもの(video_alarm_initのmotion_yuv_frame_handle_cb)だけにして、それ以外はそのまま登録する。video_alarm_threadは3枚を約0.8秒待つとtimeoutのエラーを出すので、nは4まで(28fpsで3枚が0.43秒)。


##### commandIF

```
night [on|off|auto]
```

night lightのon/off/自動の切り替え設定。



### opendir.c

##### hook point

```C
/lib/libc.so.0 : DIR *opendir(const char *pathname)
```

iCamera_appのtimelapseの記録イベントを検知してstdoutにwebhook用のメッセージを出力する。

iCamera_appのtimelapseのWebHookを使わないなら不要。



### remove.c

##### hook point

```C
/lib/libc.so.0 : int remove(const char *pathname)
```

iCamera_appのtimelapseの完了イベントを検知してstdoutにwebhook用のメッセージを出力する。

iCamera_appは59分の定期録画を削除した時に、置き場所のdirectoryも空ならremoveする。mp4write sdでは/media/mmc/tmpが消えて、以後の録画がすべて失敗し、alarmの録画の失敗が続くとメモリを使い切るため、このdirectoryのremoveは何もせずに0を返す。



### resolv_conf.c

##### hook point

```C
libc : int sprintf(char *str, const char *format, ...)
```

iCamera_app(netServ.c)はshellのコマンドで/etc/resolv.confにDNSサーバーを書く。netserv_initとstation modeへの切り替えで`echo "# HUALAI DNS #" > /etc/resolv.conf`で中身を消し、DHCPの後にinit_netで固定している8.8.8.8と8.8.4.4を`echo "nameserver %s" >> /etc/resolv.conf`で追加する。そのためudhcpcが同じファイルに書いたDHCPのDNSサーバーが消え、ルーターで外部へのDNSを止めてPi-holeなどを強制しているネットワークでは名前解決ができなくなる。

この2つのformatのsprintfは何もしないコマンド(`:`)を返し、DHCPのDNSサーバーをそのまま使う。

### setlinebuf.c

iCamera_appのstdout出力がバファリングされるため、lineごとに出力するように設定。

イベント検知のために使用。



### timelapse.c

##### commandIF

```
timelapse [<filename> <interval> <numOfTimes> <fps>]
timelapse stop
timelapse restart
timelapse close
timelapse mp4 <filename>
```

timelapse videoを録画する。

引数無しは現在の記録状態を返す。

最終的にinterval間隔でnumOfTimes回のフレームをfpsのフレームレートで再生されるfilenameで指定したmp4ファイルを作成するが、開始時は同名の拡張子が_mp4, stszの名前の中間ファイルを生成する。

stopは記録を停止する。

restartはstopした記録を再開する。

closeは記録を停止してmp4ファイルを生成する。

mp4は停止していて中間ファイルが残った状態のものをmp4ファイルに変換する。



### timestamp.c

##### commandIF

```
timestamp [100|75|67|50]
```

Main HD(ch0, ch3)のタイムスタンプの大きさを変える。引数が無い場合は現在の大きさを返す。起動時はhack.iniのTIMESTAMP_SIZEを使う。

##### hook point

```c
/system/lib/liblocalsdk.so : int local_sdk_video_osd_set_parameters(int ch, struct osdParams_st *params)
```

liblocalsdkはOSDのグループごとの設定(get_osd_params)を持ち、毎秒g_osdTimestampMutexの中でタイムスタンプを描き直す。scaleDenとscaleNumが違うと原寸で描いてから縮小し、縮小した幅で詰めて領域のバッファに書く。領域のバッファと大きさは起動時にsample_osd_initがその時の縮小率で決める。

そのため起動時はiCamera_appが設定する原寸のままにして(バッファが最大になる)、その後で設定値のx, y, scaleDen, scaleNumとIMP_OSD_SetRgnAttrの領域の大きさを書き換える。右下の位置は保つ。起動時はOSDが動き出すまで待ってから変える。

この関数のフックでは、iCamera_appが設定した値から設定値の位置を探す(ATOM Cam2とSwingで構造体の位置が違う)。Sub 360pは変えない。必要な関数が見つからないファームウェアでは原寸のままにする。

### usb_power.c

iCamera_appからのUSB VBUS制御を無視する。



### user_config.c

##### commandIF

```
config <name> [<value>]
```

iCamera_app内部のuser_configの値の取得と設定。

valueを指定しなければそのnameの値を取得する。

valueを指定した場合はそのnameの値にvalueを設定する。

ただし、ファイルへの書き出しはされないため別途ファイルに書く必要がある。

変更している値の意味を理解した上で使用する事。

##### hook point

```C
/lib/libc.so.0 : int strncmp(const char *s1, const char *s2, size_t size)
```

iCamera_appの内部変数のget/setをするために内部変数テーブルのポインタを取得する。

Get/SetUserConfig()でget/setするが、setで/atom/config/.user_configファイルは変更されないので恒久化するには別途更新する必要がある。



### video_callback.c

##### commandIF

```
video [<ch:default 0>] [on|off]
```

v4l2loopbackの各chのvideoのcaptureのon/off。

引数無し、chのみ指定の場合は現在の設定値を返す。

##### hook point

```C
/system/lib/liblocalsdk.so : int local_sdk_video_set_encode_frame_callback(int sch, void *callback) 
```

VideoのH264/265 frameを横取りするため、callback設定関数で設定されるcallback関数を置き換える処理。

置き換えたcallback関数でv4l2loopbackデバイスにデータを横流しして、iCamera_appの本来のcallbackに戻る処理をする。



### video_control.c

##### commandIF

```
video flip [normal/flip/mirror/flip_mirror]
video cont 0 - 255(center:128)
video bri 0 - 255(center:128)
video sat 0 - 255(center:128)
video sharp 0 - 255(center:128)
video sinter 0 - 255(center:128)
video temper 0 - 255(center:128)
video aecomp 0 - 255
video aeitmax 0-
video dpc 0 - 255
video drc 0 - 255
video hilight 0 - 10
video again 0 -
video dgain 0 -
video expr manual|auto <time>
video bitrate <ch> 10-3000(kbps)|auto
video fps <ch> 1-30(fps)|auto
```

videoの各種パラメータ設定。よくわからないものもある。

引数無しの場合は現在の設定値を表示する。

video flipは画面の上下左右の反転。

video contはコントラスト設定。

video briはブライトネス設定。

video satはサチュレーション設定。

video sharpはシャープネス設定。

video aecompは自動露出設定。

video aeitmaxは自動露出関連、よくわからない。

video dpc,drc,hilight,again, dgainこのあたりもよくわからない。

video exprは露出設定のauto/manualの切り替えだけど、manualだと安定しない。

video bitrate, fpsはH264/H265のvbrのbitrateとフレームレート設定。

##### hook point

```c
/system/lib/liblocalsdk.so : int local_sdk_video_set_kbps(int ch, int kbps)
```

```c
/system/lib/liblocalsdk.so : int local_sdk_video_set_fps(int ch, int kbps)
```

```c
/system/lib/libimp.so : int IMP_Encoder_CreateChn(int ch, unsigned char *attr)
```

Videoの BitRate, FrameRate, GOPの設定をユーザー設定値に変更する処理。

IMP_Encoder_CreateChnで最初に設定されたGOPとfpsは最大値に設定されるため、以降でこの値以上の値を設定することはできない。

また、GOPはfpsで割り切れる必要がある。

hack.iniのJPEG_QUALITYが設定されている場合、JPEGのチャンネル(eProfileが4)のiInitialQP(attr + 48)をその値に置き換えて、静止画のJPEG画質を変える。

video jpegq [1-100]で起動後に画質を変える。引数が無い場合は現在の画質を返す。JPEGの画質はチャンネルを作る時に決まり、IMPに変更する関数が無いため(IMP_Encoder_SetChnAttrRcModeは受け付けるが反映されない)、video_param_set_mutexの中でIMP_Encoder_GetChnAttrで設定を読み、UnRegisterChn, DestroyChn, CreateChn, RegisterChnでチャンネルを作り直す。JPEGの取得(local_sdk_video_get_jpeg, local_sdk_video_get_jpeg_data, jpeg.c)はすべてこのmutexの中でStartRecvPicからStopRecvPicまでを行うので、作り直す間にチャンネルは使われていない。登録先のグループはIMP_Encoder_RegisterChnのフックで覚えておく。

### wait_motion.c

##### commandIF

```
waitMotion [<timeout>] 
```

動体検知の状態が変化するのを待つ。

timeoutを指定しないと待ち続ける。

検知した場合、```detect <left> <right> <top> <bottom> <pan> <tilt>```の値を返す。

検知が外れた場合、```clear```を返す。

##### hook point

```
/system/lib/liblocalsdk.so : int local_sdk_video_osd_update_rect(int ch, int display, struct RectInfoSt *rectInfo)
```

AtomCamSwingでiCamera_appの動体検知の枠描画から追尾目標を計算して返す処理。



### ppcs_login.c

##### hook point

```C
libPPCS_API.so : int PPCS_LoginStatus_Check(char *bLoginStatus)
```

iCamera_app(shangyun.c)はP2Pサーバーへのログイン状態をこの関数で確認して保持し、ログインしていない間はalarm_event_handleが検知を捨てる。インターネットに接続できないとalarm_recordに記録されないため（#142）、ログインできていなくてもログイン済みとして返す。アプリからのリモート視聴はもともとサーバーが必要なので影響しない。

### property.c

##### commandIF

```
property
property raw <item> <val>
property nightVision [on|off|auto] 
property nightCutThr [dark|darkness] 
property IrLED [on|off] 
property motionDet [on|off] 
property motionLevel [low|mid|high] 
property soundDet [on|off] 
property soundLevel [low|mid|high] 
property cautionDet [on|off] 
property drawBoxSwitch [on|off] 
property recordType [cont|motion] 
property indicator [on|off] 
property horSwitch [on|off] 
property verSwitch [on|off] 
property rotate [on|off] 
property audioRec [on|off] 
property timestamp [on|off] 
property watermark [on|off] 
property motionArea [all|rect] [<sx> <sy> <width> <height>]
```

MobileAppのUIからの操作に相当するコマンド群。

propertyはlist形式で現在値を出力

property rawはitemとvalを直接値で指定（主にdebug用）

property nightVisionはナイトビジョンのオン／オフ／自動の切り替え
property nightCutThrはナイトビジョン自動の時の切り替えタイミング。暗い／非常に暗い
property IrLEDはナイトビジョン用赤外線ライトのオン／オフ
property motionDetはモーション検知のオン／オフ
property motionLevel はモーション検知の感度調整。高／中／低
property soundDetはサウンド検出のオン／オフ
property soundLevelはサウンド検出の感度調整。高／中／低
property cautionDetは火災／CO警報機音検知のオン／オフ
property drawBoxSwitchはモーションタグのオン／オフ
property recordTypeは録画モードの切り替え。モーション検知時のみ／連続録画
property indicatorはステータスランプのオン／オフ
property horSwitchは画像水平反転のオン／オフ
property verSwitchは画像垂直反転のオン／オフ
property rotateは画像水平垂直反転のオン／オフ
property audioRecは録音のオン／オフ
property timestampはタイムスタンプのオン／オフ
property watermarkはロゴのオン／オフ
property motionAreaは検知領域の切り替え
property raw以外は引数無しの場合は現在値を返す。

##### hook point

Constructor set_property_initでiCamera_appの.rodataからp2p recv protocolの文字列を検索、.text内でそこを参照している箇所を探し出し、その関数を呼び出している関数の先頭アドレスを求めている。

これを

```
void ProtocolSetProperty(char * buf1, char *req, char *res);
```

と定義して、req, resのjson文字列でアクセスしてAPIを呼び出している。

