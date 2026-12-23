# load_ini KEY... : set the shell variables KEY... from hack.ini, in one pass
#
# Sourced as /atom_patch/system_bin/load_ini.sh, or as /tmp/system/bin/load_ini.sh in the chroot
# /atom environment. The value is all that follows the first "=", without the spaces around it, so
# it may contain "=" itself. A key that is not in the file is set to "". Quote the variables where
# they are used: URLs and passwords may contain characters special to the shell.

HACK_INI=/tmp/hack.ini

load_ini()
{
  eval "$(awk -v keys="$*" '
    BEGIN {
      n = split(keys, key, " ");
      for(i = 1; i <= n; i++) val[key[i]] = "";
    }
    {
      p = index($0, "=");
      if(!p) next;
      k = substr($0, 1, p - 1);
      gsub(/[ \t]/, "", k);
      if(!(k in val)) next;
      v = substr($0, p + 1);
      gsub(/^[ \t]+|[ \t\r]+$/, "", v);
      gsub(/\047/, "\047\"\047\"\047", v);
      val[k] = v;
    }
    END {
      for(i = 1; i <= n; i++) printf("%s=\047%s\047\n", key[i], val[key[i]]);
    }
  ' $HACK_INI)"
}
