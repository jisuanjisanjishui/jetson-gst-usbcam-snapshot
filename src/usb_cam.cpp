#include <string>
#include <memory>
#include <signal.h>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <fstream>

#include <iomanip>
#include <yaml-cpp/yaml.h>
#include <gst/app/gstappsink.h>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/string.hpp"
#include "cv_bridge/cv_bridge.h"
#include "image_transport/image_transport.hpp"
#include "opencv2/opencv.hpp"
#include "camera/srv/save_image.hpp"  // 自定义服务的头文件

namespace fs = std::filesystem;
int t = 0;
// 捕捉 Ctrl+C 信号的处理函数
void signal_handler([[maybe_unused]] int signal) {
    
    rclcpp::shutdown();
}

// 定义自定义节点类，继承自 rclcpp::Node
class CameraNode : public rclcpp::Node {
public:
    

    CameraNode() : Node("usb_cam_forward"), frame_count_(0) {

        gst_init(nullptr, nullptr);
        
        // 声明参数

        this->declare_parameter<std::string>("CONFIG", "");
        this->declare_parameter<bool>("show_video", false);
        this->declare_parameter<float>("fps", 30.0);
        // 获取参数

        this->get_parameter("CONFIG", CONFIG_);
        this->get_parameter("fps", fps_);
        this->get_parameter("show_video", show_video_);

        GError* error = nullptr;
        pipeline_ = gst_parse_launch(CONFIG_.c_str(), &error);

        if (!pipeline_ || error) {
            RCLCPP_ERROR(this->get_logger(), "GStreamer pipeline failed: %s", error->message);
            g_error_free(error);
            rclcpp::shutdown();
            return;
        }
        photosink_ = gst_bin_get_by_name(GST_BIN(pipeline_), "photosink");
        videosink_ = gst_bin_get_by_name(GST_BIN(pipeline_), "videosink");
        if (!photosink_ || !videosink_) {
            RCLCPP_ERROR(this->get_logger(), "Failed to get appsinks from pipeline");
            rclcpp::shutdown();
            return;
        }
        g_object_set(photosink_, "sync", FALSE, "max-buffers", 1, "drop", TRUE, NULL);
        g_object_set(videosink_, "sync", FALSE, "max-buffers", 1, "drop", TRUE, NULL);
        gst_element_set_state(pipeline_, GST_STATE_PLAYING);
        gst_element_set_state(photosink_, GST_STATE_PAUSED);

        // 添加 GStreamer bus 监控，以便捕获 pipeline 错误
        GstBus* bus = gst_element_get_bus(pipeline_);
        bus_watch_id_ = gst_bus_add_watch(bus, bus_callback, this);
        gst_object_unref(bus);

        // 创建保存图片服务
        save_image_service_ = this->create_service<camera::srv::SaveImage>("save_image", std::bind(&CameraNode::save_image_callback, this, std::placeholders::_1, std::placeholders::_2));

        RCLCPP_INFO(this->get_logger(), "GStreamer pipeline started");

        // 等待 pipeline 开始产生帧
        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        // 设置显示窗口的大小
        display_width_ = 1280;
        display_height_ = 720;

        // // 创建定时器，每隔33ms（约30 FPS）执行一次

        if(show_video_){
            timer_ = this->create_wall_timer(
                std::chrono::milliseconds(int(1000.0/fps_)), std::bind(&CameraNode::capture_frame, this));

        }
        // 初始化开始时间
        start_time_ = std::chrono::high_resolution_clock::now();



        // 创建存储图像的目录
        // 加载 YAML 配置文件

        std::string config_path="/home/ou/ros2code/camera/config/config.yaml";
        YAML::Node config;
        try {
            config = YAML::LoadFile(config_path);
        } catch (const YAML::BadFile& e) {
            std::cerr << "配置文件加载失败: " << e.what() << std::endl;
            return;
        }

        // 从配置文件中读取 priorfilename
        if (!config["priorfilename"]) {
            std::cerr << "配置文件中缺少 priorfilename 字段。" << std::endl;
            return;
        }
        prior_filename_ = config["priorfilename"].as<std::string>();
        folder_path_ = "/home/ou/ros2code/camera/config/" + prior_filename_;

         // 检查文件夹是否存在，如果不存在则创建文件夹
        if (!std::filesystem::exists(folder_path_)) {
            try {
                std::filesystem::create_directories(folder_path_);  // 创建文件夹
                RCLCPP_INFO(this->get_logger(), "Created directory: %s", folder_path_.c_str());
            } catch (const std::filesystem::filesystem_error& e) {
                RCLCPP_ERROR(this->get_logger(), "Failed to create directory: %s", e.what());
                return;
            }
        }
        else //如果已经存在文件夹。那就清空该文件夹
        {
            // 清空文件夹内容
            try {
                for (const auto& entry : std::filesystem::directory_iterator(folder_path_)) {
                    std::filesystem::remove_all(entry);
                }
                RCLCPP_INFO(this->get_logger(), "Cleared existing directory: %s", folder_path_.c_str());
            } catch (const std::filesystem::filesystem_error& e) {
                RCLCPP_ERROR(this->get_logger(), "Failed to clear directory: %s", e.what());
                return;
            }
        }

    }

    ~CameraNode() {
        gst_element_set_state(pipeline_, GST_STATE_NULL);
        gst_object_unref(photosink_);
        gst_object_unref(videosink_);
        gst_object_unref(pipeline_);
        if (bus_watch_id_ > 0) {
            g_source_remove(bus_watch_id_);
        }
        cv::destroyAllWindows();

        RCLCPP_INFO(this->get_logger(), "CameraNode shutdown");
    }
private:
    // GStreamer bus 回调 - 监控 pipeline 消息
    static gboolean bus_callback([[maybe_unused]] GstBus* bus, GstMessage* message, gpointer data) {
        CameraNode* self = static_cast<CameraNode*>(data);
        switch (GST_MESSAGE_TYPE(message)) {
            case GST_MESSAGE_ERROR: {
                GError* err = nullptr;
                gchar* debug_info = nullptr;
                gst_message_parse_error(message, &err, &debug_info);
                RCLCPP_ERROR(self->get_logger(), "GStreamer ERROR from %s: %s",
                    GST_OBJECT_NAME(message->src), err->message);
                if (debug_info) {
                    RCLCPP_ERROR(self->get_logger(), "Debug info: %s", debug_info);
                    g_free(debug_info);
                }
                g_error_free(err);
                break;
            }
            case GST_MESSAGE_WARNING: {
                GError* err = nullptr;
                gchar* debug_info = nullptr;
                gst_message_parse_warning(message, &err, &debug_info);
                RCLCPP_WARN(self->get_logger(), "GStreamer WARNING from %s: %s",
                    GST_OBJECT_NAME(message->src), err->message);
                if (debug_info) {
                    g_free(debug_info);
                }
                g_error_free(err);
                break;
            }
            case GST_MESSAGE_EOS:
                RCLCPP_INFO(self->get_logger(), "GStreamer End-of-Stream");
                break;
            case GST_MESSAGE_STATE_CHANGED:
                if (GST_OBJECT_CAST(message->src) == GST_OBJECT(self->pipeline_)) {
                    GstState old_state, new_state, pending_state;
                    gst_message_parse_state_changed(message, &old_state, &new_state, &pending_state);
                    RCLCPP_DEBUG(self->get_logger(), "Pipeline state changed: %s -> %s",
                        gst_element_state_get_name(old_state),
                        gst_element_state_get_name(new_state));
                }
                break;
            default:
                break;
        }
        return TRUE;  // 保持 watch 激活
    }

    // 成员变量
    GstElement* pipeline_;
    GstElement* photosink_;
    GstElement* videosink_;
    guint bus_watch_id_ = 0;
    std::string output_dir_;

    std::chrono::steady_clock::time_point last_log_time_{std::chrono::steady_clock::now()};
    
    std::string device_,enc_,IP_,CONFIG_;
    int width_, height_, framerate_, bitrate_;
    bool show_video_;
    int PORT_;
    int display_width_, display_height_;
    int frame_count_;
    float fps_;
    std::chrono::time_point<std::chrono::high_resolution_clock> start_time_;

    // 定时器
    rclcpp::TimerBase::SharedPtr timer_;

    // 保存图片服务
    rclcpp::Service<camera::srv::SaveImage>::SharedPtr save_image_service_;

    std::string prior_filename_;
    std::string folder_path_;

    // 定时器回调函数：从 videosink 拉帧显示
    void capture_frame() {
    
        GstSample* sample = gst_app_sink_try_pull_sample(GST_APP_SINK(videosink_), 50 * GST_MSECOND);
        if (!sample) {
            // 没有样本可用，检查 pipeline 状态
            GstState state, pending;
            gst_element_get_state(pipeline_, &state, &pending, 0);
            if (state == GST_STATE_PLAYING) {
                RCLCPP_WARN_THROTTLE(this->get_logger(), *this->get_clock(), 5000,
                    "No frame from videosink (pipeline is PLAYING)");
            } else {
                RCLCPP_ERROR_THROTTLE(this->get_logger(), *this->get_clock(), 5000,
                    "Pipeline not in PLAYING state (current: %s, pending: %s)",
                    gst_element_state_get_name(state),
                    gst_element_state_get_name(pending));
            }
            return;
        }

        GstBuffer* buffer = gst_sample_get_buffer(sample);
        GstMapInfo map;
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            // videosink 输出 BGRx 格式 (320x240, 4字节/像素)
            cv::Mat bgrx(cv::Size(1920, 1080), CV_8UC4, map.data);
            cv::Mat image;
            cv::cvtColor(bgrx, image, cv::COLOR_BGRA2BGR);

            if (show_video_) {
                cv::Mat resized_image;
                cv::resize(image, resized_image, cv::Size(display_width_, display_height_));
                cv::imshow("Captured Video", resized_image);
                if (cv::waitKey(1) == 27) {  // 按下 ESC 键退出
                    rclcpp::shutdown();
                }
            }

            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);

        // 计算并显示 FPS
        frame_count_++;

        auto end_time = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> elapsed = end_time - start_time_;

        if (elapsed.count() >= 1.0) {  // 更新一次
            double fps = frame_count_ / elapsed.count();
            RCLCPP_INFO_STREAM(this->get_logger(), "FPS: " << fps);
            frame_count_ = 0;
            start_time_ = end_time;
        }
    }

    bool on_new_sample(const std::string &file) {
        GstSample* sample = gst_app_sink_try_pull_sample(GST_APP_SINK(photosink_), 50 * GST_MSECOND);
        if (sample == nullptr)
        {
            return false;
        }
        GstBuffer* buffer = gst_sample_get_buffer(sample);
        GstMapInfo map;
        std::ostringstream filename;

        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        auto now = std::chrono::system_clock::now();
        auto t = std::chrono::system_clock::to_time_t(now);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()) % 1000;

        
        filename << file;

        std::ofstream outfile(filename.str(), std::ios::binary);
        outfile.write(reinterpret_cast<char*>(map.data), map.size);
        outfile.close();

        gst_buffer_unmap(buffer, &map);
        }

        gst_sample_unref(sample);

        // 帧数统计

        auto now = std::chrono::steady_clock::now();

        return true;
    }
    // 保存图片的回调函数
    void save_image_callback(const std::shared_ptr<camera::srv::SaveImage::Request> request,
                             std::shared_ptr<camera::srv::SaveImage::Response> response) {


       

        // 获取当前时间戳（秒和微秒形式）
        auto now = std::chrono::system_clock::now();
        auto duration = now.time_since_epoch();
        long seconds = std::chrono::duration_cast<std::chrono::seconds>(duration).count();
        long microseconds = std::chrono::duration_cast<std::chrono::microseconds>(duration).count() % 1000000;

        // 格式化时间戳为 "秒_微秒" 的字符串
        std::ostringstream timestamp;
        timestamp << seconds << "." << microseconds;

        std::string filename = folder_path_ + "/" + timestamp.str() + ".jpg";

        // 如果请求中指定了路径，使用请求的路径，否则使用生成的文件名
        std::string final_filename = request->file_path.empty() ? filename : request->file_path;


       

        if (on_new_sample(final_filename)) {
            response->success = true;
            response->message = "Image saved as " + final_filename;
        } else {
            RCLCPP_ERROR(this->get_logger(), "save failed");
            response->success = false;
            response->message = "No image available to save.";
        }
    }
// ros2 service call /save_image camera/srv/SaveImage "{file_path: '/home/khadas/save_test/test.png'}"

};

int main(int argc, char **argv) {
    // 初始化 ROS 2 节点
    rclcpp::init(argc, argv);

    // 捕捉 Ctrl+C 信号
    signal(SIGINT, signal_handler);

    // 创建 CameraNode 并通过 rclcpp::spin 运行
    auto node = std::make_shared<CameraNode>();
    rclcpp::spin(node);

    rclcpp::shutdown();
    return 0;
}
