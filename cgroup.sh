sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory8G
sudo echo 8G > /sys/fs/cgroup/memory8G/memory.max

sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory4G
sudo echo 4G > /sys/fs/cgroup/memory4G/memory.max

sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory12G
sudo echo 12G > /sys/fs/cgroup/memory12G/memory.max

sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory6G
sudo echo 6G > /sys/fs/cgroup/memory6G/memory.max

sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory2G
sudo echo 2G > /sys/fs/cgroup/memory2G/memory.max

sudo cgcreate -t $USER:$USER -a $USER:$USER -g memory:/memory10G
sudo echo 10G > /sys/fs/cgroup/memory10G/memory.max