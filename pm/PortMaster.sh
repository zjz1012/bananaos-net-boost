#!/bin/bash
# PortMaster（portmaster.games）在 BananaOS 上的入口，由「国内网络加速」外挂替换。
#
# 原版的入口在 /roms/ports/PortMaster.sh，安装时会备份成 PortMaster.sh.before-netboost。
# 改的只有 PYTHONPATH：Python 启动时会自动 import sitecustomize，修复全在
# /data/banana-net/pm/sitecustomize.py 里，不动 PortMaster 自己的任何文件，
# 所以它自我更新之后依然有效。
#
# 还原：把备份改回名字，再删掉 /data/banana-net/pm 即可。
export PYTHONPATH=/data/banana-net/pm${PYTHONPATH:+:$PYTHONPATH}
exec bash /roms/ports/PortMaster/PortMaster.sh
