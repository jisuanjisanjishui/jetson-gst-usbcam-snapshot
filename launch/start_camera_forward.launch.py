# 保存为：camera_usb_cam_forward.launch.py

from launch import LaunchDescription
from launch.actions import ExecuteProcess
from launch_ros.actions import Node

def generate_launch_description():
  video_device = "/dev/video0"  # 👉 手动修改这里

  # GStreamer 管道 - videoscale 用于分辨率缩放
#   pipeline = f'''v4l2src device={video_device} ! image/jpeg,width=2592,height=1944,framerate=20/1 ! tee name=t \
# t. ! queue ! nvv4l2decoder mjpeg=1 ! nvvidconv flip-method=0 ! video/x-raw(memory:NVMM),format=NV12,width=1280,height=960 ! nvv4l2h264enc bitrate=1000000 preset-level=1 insert-sps-pps=true maxperf-enable=1 ! h264parse ! rtph264pay ! udpsink host=192.168.1.123 port=7002 sync=false async=false \
# t. ! queue ! nvv4l2decoder mjpeg=1 ! nvvidconv flip-method=0 ! video/x-raw,format=BGRx,width=320,height=240 ! appsink name=videosink emit-signals=true drop=true max-buffers=1 \
# t. ! queue ! nvv4l2decoder mjpeg=1 ! nvvidconv flip-method=0 ! video/x-raw(memory:NVMM),format=NV12,width=640,height=480 ! nvv4l2h264enc bitrate=1500000 insert-sps-pps=true ! h264parse config-interval=1 ! rtph264pay config-interval=1 pt=96 mtu=1400 ! udpsink host=127.0.0.1 port=5001 sync=false async=false \
# t. ! queue ! nvv4l2decoder mjpeg=1 ! nvvidconv flip-method=0 ! video/x-raw(memory:NVMM),format=NV12 ! nvjpegenc quality=100 idct-method=islow ! jpegparse ! appsink name=photosink \
# '''

  # pipeline = f'''v4l2src device={video_device} ! image/jpeg,width=1920,height=1080,framerate=30/1 ! tee name=t \
  # t. ! queue ! jpegdec ! videoflip method=none ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=1280,height=960 ! x264enc bitrate=1000 tune=zerolatency ! h264parse ! rtph264pay ! udpsink host=127.0.0.1  port=8092 sync=false async=false \
  # t. ! queue ! jpegdec ! videoflip method=none ! videoconvert ! videoscale ! video/x-raw,format=BGRx,width=1920,height=1080 ! appsink name=videosink emit-signals=true drop=true max-buffers=1 \
  # t. ! queue ! jpegdec ! videoflip method=none ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=640,height=480 ! x264enc bitrate=1500 tune=zerolatency ! h264parse config-interval=1 ! rtph264pay config-interval=1 pt=96 mtu=1400 ! udpsink host=127.0.0.1 port=8093 sync=false async=false \
  # t. ! queue ! jpegdec ! videoflip method=none ! videoconvert ! videoscale ! video/x-raw,width=640,height=480 ! jpegenc quality=100 ! jpegparse ! appsink name=photosink
  # '''

  # // 优化后：解码仅1次、无冗余转换、队列丢帧、编码器最低CPU、全链路静默同步
  pipeline = f'''v4l2src device={video_device} ! image/jpeg,width=1920,height=1080,framerate=30/1 ! 
  jpegdec ! tee name=t t. ! queue leaky=2 max-size-buffers=2 

  t. ! queue max-size-buffers=2 leaky=2 ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=1280,height=960 ! 
  x264enc speed-preset=ultrafast tune=zerolatency bitrate=1000 ! h264parse ! rtph264pay ! udpsink host=127.0.0.1 port=8092 sync=false async=false 

  t. ! queue max-size-buffers=2 leaky=2 ! videoconvert ! video/x-raw,format=BGRx,width=1920,height=1080 ! 
  appsink name=videosink emit-signals=true drop=true max-buffers=1 sync=false 

  t. ! queue max-size-buffers=2 leaky=2 ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=640,height=480 ! 
  x264enc speed-preset=ultrafast tune=zerolatency bitrate=1500 ! h264parse config-interval=1 ! rtph264pay config-interval=1 pt=96 mtu=1400 ! udpsink host=127.0.0.1 port=8093 sync=false async=false 

  t. ! queue max-size-buffers=2 leaky=2 ! videoscale ! video/x-raw,width=640,height=480 ! 
  jpegenc quality=85 ! jpegparse ! appsink name=photosink drop=true max-buffers=1 sync=false'''

  return LaunchDescription([
    ExecuteProcess(cmd=[f"v4l2-ctl -d {video_device} --set-ctrl=auto_exposure=3"], shell=True),
    # ExecuteProcess(cmd=[f"v4l2-ctl -d {video_device} --set-ctrl=gain=100"],        shell=True),  # 该摄像头不支持 gain 控制
    ExecuteProcess(cmd=[f"v4l2-ctl -d {video_device} --set-ctrl=gamma=100"],       shell=True),
    ExecuteProcess(cmd=[f"v4l2-ctl -d {video_device} --set-ctrl=saturation=100"], shell=True),
    Node(package='camera',
         executable='usb_cam_forward',
         name='usb_cam_forward',
         output='screen',
         parameters=[
          {'CONFIG': pipeline},
          {'show_video': True},
          {'fps': 30.0},
          {'set_camera_params': False}
        ]),
  ])

