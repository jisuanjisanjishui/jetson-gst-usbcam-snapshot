#include "rclcpp/rclcpp.hpp"
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <yaml-cpp/yaml.h>

namespace fs = std::filesystem;

class CaptureNode : public rclcpp::Node {
public:
  CaptureNode() : Node("capture_node") {
    gst_init(nullptr, nullptr);


    // 自动创建文件夹
    std::string parent_dir = "/home/khadas/roaf3d_ws_loop/HighFrqCap";
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm* tm_ptr = std::localtime(&t);
    std::ostringstream oss;
    oss << std::put_time(tm_ptr, "%Y-%m-%d_%H-%M-%S");

    output_dir_ = parent_dir + "/" + oss.str();

    // 自动创建 HighFrqCap 及其子目录
    fs::create_directories(output_dir_);
    RCLCPP_INFO(this->get_logger(), "create_directories %s", output_dir_.c_str());



    // 声明并获取参数（launch中传入）
    std::string pipeline_desc = this->declare_parameter<std::string>(
        "pipeline_desc",
        ""
    );

    GError* error = nullptr;
    pipeline_ = gst_parse_launch(pipeline_desc.c_str(), &error);

    if (!pipeline_ || error) {
      RCLCPP_ERROR(this->get_logger(), "GStreamer pipeline failed: %s", error->message);
      g_error_free(error);
      rclcpp::shutdown();
      return;
    }

    appsink_ = gst_bin_get_by_name(GST_BIN(pipeline_), "sink");
    g_object_set(appsink_, "emit-signals", TRUE, "sync", FALSE, "max-buffers", 1, "drop", TRUE, NULL);

    g_signal_connect(appsink_, "new-sample", G_CALLBACK(on_new_sample), this);

    

    
    RCLCPP_INFO(this->get_logger(), "Pipeline started with: %s", pipeline_desc.c_str());
    gst_element_set_state(pipeline_, GST_STATE_PLAYING);
  }

  ~CaptureNode() {
    gst_element_set_state(pipeline_, GST_STATE_NULL);
    gst_object_unref(appsink_);
    gst_object_unref(pipeline_);
  }

private:
  std::atomic<int> frame_count_{0};
  std::chrono::steady_clock::time_point last_log_time_{std::chrono::steady_clock::now()};

  // 回调函数
  static GstFlowReturn on_new_sample(GstAppSink* sink, gpointer user_data) {
    auto* self = static_cast<CaptureNode*>(user_data);
    GstSample* sample = gst_app_sink_pull_sample(sink);
    GstBuffer* buffer = gst_sample_get_buffer(sample);
    GstMapInfo map;
    std::ostringstream filename;

    if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
      auto now = std::chrono::system_clock::now();
      auto t = std::chrono::system_clock::to_time_t(now);
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now.time_since_epoch()) % 1000;

      
      filename << self->output_dir_ << "/"
               << std::put_time(std::localtime(&t), "%Y%m%d_%H%M%S")
               << "_" << std::setw(3) << std::setfill('0') << ms.count()
               << ".jpg";

      std::ofstream outfile(filename.str(), std::ios::binary);
      outfile.write(reinterpret_cast<char*>(map.data), map.size);
      outfile.close();

      gst_buffer_unmap(buffer, &map);
    }

    gst_sample_unref(sample);

    // 帧数统计
    self->frame_count_++;

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - self->last_log_time_).count();

    if (elapsed >= 1) {
      RCLCPP_INFO(self->get_logger(), "Current FPS: %d", self->frame_count_.load());
      self->frame_count_ = 0;
      self->last_log_time_ = now;
    }



    // RCLCPP_INFO(self->get_logger(), "Saved image to: %s", filename.str().c_str());

    return GST_FLOW_OK;
  }

  GstElement* pipeline_;
  GstElement* appsink_;
  std::string output_dir_;
};



int main(int argc, char* argv[]) {
  rclcpp::init(argc, argv);
  rclcpp::spin(std::make_shared<CaptureNode>());
  rclcpp::shutdown();
  return 0;
}
