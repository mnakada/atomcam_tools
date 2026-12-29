// The backup file of the settings: the same KEY=value lines as hack.ini, so that it can also be put on the SD-Card as
// hack.ini. What belongs to the camera and not to hack.ini is in the comment lines at its top.

// shown by the page, but not in hack.ini (see cgi-bin/hack_ini.cgi)
const InfoKeys = ['PRODUCT_MODEL', 'HOSTNAME', 'HWADDR', 'appver', 'ATOMHACKVER'];

// passwords, and URLs that often contain a key
const SecretKeys = [
  'DIGEST', 'RTSP_PASSWD', 'ONVIF_PASSWD', 'STORAGE_CIFSPASSWD', 'HOMEKIT_PIN',
  'RTMP_URL', 'WEBHOOK_URL', 'HEALTHCHECK_PING_URL', 'CUSTOM_ZIP_URL',
];

// two cameras must not have the same ones
const DeviceKeys = ['HOSTNAME', 'HOMEKIT_SETUP_ID', 'HOMEKIT_DEVICE_ID', 'HOMEKIT_PIN'];

const has = (obj, key) => Object.prototype.hasOwnProperty.call(obj, key);

export function makeConfigFile(config, withSecrets) {
  const lines = ['# atomcam_tools hack.ini'];
  for(const key of InfoKeys) lines.push(`# ${key}=${config[key]}`);
  for(const key of Object.keys(config)) {
    if(InfoKeys.includes(key)) continue;
    if(!withSecrets && SecretKeys.includes(key)) continue;
    lines.push(`${key}=${config[key]}`);
  }
  return lines.join('\n') + '\n';
}

// config: the settings of this camera
// returns { error: 'invalid' | 'old' | 'new' } or { values: { KEY: value }, otherCamera: boolean }
export function parseConfigFile(text, config) {
  const values = {};
  const info = {};
  for(const line of text.replace(/^\uFEFF/, '').split(/\r?\n/)) {
    const m = line.match(/^(#?)[ \t]*([A-Za-z0-9_]+)[ \t]*=(.*)$/);
    if(!m || !has(config, m[2])) continue;
    if(InfoKeys.includes(m[2])) {
      info[m[2]] = m[3].trim();
    } else if(!m[1]) {
      values[m[2]] = m[3].trim();
    }
  }
  if(!Object.keys(values).some(key => key !== 'CONFIG_VER')) return { error: 'invalid' };

  // hack_ini_reconfig.sh converts an old file at boot
  const version = ver => ver.split('.').reduce((v, n) => v * 1000 + (parseInt(n) || 0), 0);
  const diff = version(values.CONFIG_VER ?? '') - version(config.CONFIG_VER);
  if(diff) return { error: diff < 0 ? 'old' : 'new' };

  // hack.ini itself has no HWADDR. The device ID of HomeKit is made from it.
  const id = info.HWADDR || values.HOMEKIT_DEVICE_ID;
  const own = info.HWADDR ? config.HWADDR : (config.HOMEKIT_DEVICE_ID || config.HWADDR);
  const otherCamera = !!id && (id !== own);
  if(info.HOSTNAME) values.HOSTNAME = info.HOSTNAME;
  if(otherCamera) DeviceKeys.forEach(key => delete values[key]);
  return { values, otherCamera };
}
