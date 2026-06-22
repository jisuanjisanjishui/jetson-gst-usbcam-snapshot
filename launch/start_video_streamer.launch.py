# 保存为：camera_video_streamer_min.launch.py

from launch import LaunchDescription
from launch.actions import ExecuteProcess
from launch_ros.actions import Node

def generate_launch_description():
  # 你的 GStreamer 管道，保持与脚本一致（含 {output} 占位符）
#   pipeline = '''v4l2src do-timestamp=true device=/dev/video0 ! image/jpeg,width=2592,height=1944,framerate=20/1 ! \
# tee name=t \
# t. ! queue ! nvv4l2decoder mjpeg=1 ! nvvidconv flip-method=0 ! "video/x-raw(memory:NVMM),format=NV12,width=2592,height=1944,framerate=20/1" ! \
# nvv4l2h264enc preset-level=4 control-rate=1 bitrate=20000000 maxperf-enable=0 iframeinterval=20 idrinterval=20 insert-sps-pps=true insert-aud=true insert-vui=true ! \
# h264parse config-interval=2 ! video/x-h264,stream-format=avc,alignment=au ! mp4mux faststart=true streamable=true fragment-duration=50 ! filesink location={output} sync=false'''
  pipeline = '''v4l2src do-timestamp=true device=/dev/video0 ! image/jpeg,width=1920,height=1080,framerate=30/1 ! \
  jpegdec ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=1920,height=1080 ! \
  x264enc bitrate=20000 tune=zerolatency ! h264parse config-interval=1 ! \
  video/x-h264,stream-format=avc,alignment=au ! \
  mp4mux faststart=true streamable=true fragment-duration=50 ! \
  filesink location={output} sync=false'''

  return LaunchDescription([
    # 对应你的 v4l2-ctl 预设
    ExecuteProcess(cmd=["v4l2-ctl -d /dev/video0 --set-ctrl=gain=0"],        shell=True),
    ExecuteProcess(cmd=["v4l2-ctl -d /dev/video0 --set-ctrl=gamma=100"],      shell=True),
    ExecuteProcess(cmd=["v4l2-ctl -d /dev/video0 --set-ctrl=saturation=100"], shell=True),
    ExecuteProcess(cmd=["v4l2-ctl -d /dev/video0 --set-ctrl=auto_exposure=3"],shell=True),
    ExecuteProcess(cmd=['echo "run shell"'],shell=True),


    # 等价于：ros2 run camera video_streamer --ros-args -p gstreamer_pipeline="$PIPELINE"
    Node(
      package='camera',
      executable='video_streamer',
      name='video_streamer',
      output='screen',
      parameters=[{'gstreamer_pipeline': pipeline}],
    ),
  ])
