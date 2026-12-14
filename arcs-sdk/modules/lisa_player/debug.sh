echo "开始编译"
sh build.sh

if [ -f ./output/bin/player-demo ];then
    echo "开始测试"
    ./output/bin/player-demo | tee debug.log
fi
