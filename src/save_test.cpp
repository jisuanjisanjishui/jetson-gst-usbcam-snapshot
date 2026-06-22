#include <chrono>
#include <memory>
#include <string>
#include <rclcpp/rclcpp.hpp>
#include "camera/srv/save_image.hpp"  // 自定义服务头文件

using namespace std::chrono_literals;

class SaveImageClient : public rclcpp::Node {
public:
    SaveImageClient() : Node("save_image_client"), success_count_(0) {
        // 声明参数，并设置默认值
        this->declare_parameter<double>("call_frequency", 1.0);
        this->declare_parameter<std::string>("image_extension", "jpg");

        // 创建服务客户端
        client_ = this->create_client<camera::srv::SaveImage>("save_image");

        // 等待服务可用
        while (!client_->wait_for_service(1s)) {
            if (!rclcpp::ok()) {
                RCLCPP_ERROR(this->get_logger(), "Interrupted while waiting for the service. Exiting.");
                rclcpp::shutdown();
                return;
            }
            RCLCPP_INFO(this->get_logger(), "Service not available, waiting again...");
        }

        // 获取参数值并设置定时器
        double frequency;
        this->get_parameter("call_frequency", frequency);
        auto interval = std::chrono::duration<double>(1.0 / frequency);

        timer_ = this->create_wall_timer(interval, std::bind(&SaveImageClient::call_service, this));

        // 每秒打印统计数据
        stats_timer_ = this->create_wall_timer(1s, std::bind(&SaveImageClient::print_statistics, this));
    }

private:
    rclcpp::Client<camera::srv::SaveImage>::SharedPtr client_;
    rclcpp::TimerBase::SharedPtr timer_;
    rclcpp::TimerBase::SharedPtr stats_timer_;

    int success_count_; // 统计成功次数

    void call_service() {
        auto request = std::make_shared<camera::srv::SaveImage::Request>();

        // 获取文件扩展名参数
        std::string extension;
        this->get_parameter("image_extension", extension);

        // 构造文件路径
        // request->file_path = "/home/khadas/save_test/test." + extension;

        client_->async_send_request(request, [this](rclcpp::Client<camera::srv::SaveImage>::SharedFuture future) {
            try {
                auto response = future.get();
                if (response->success) {
                    RCLCPP_INFO(this->get_logger(), "Image saved successfully: %s", response->message.c_str());
                    success_count_++; // 成功调用计数
                } else {
                    RCLCPP_ERROR(this->get_logger(), "Failed to save image: %s", response->message.c_str());
                }
            } catch (const std::exception &e) {
                RCLCPP_ERROR(this->get_logger(), "Service call failed: %s", e.what());
            }
        });
    }

    void print_statistics() {
        RCLCPP_INFO(this->get_logger(), "Successful calls in the last second: %d", success_count_);
        success_count_ = 0; // 每秒清零计数器
    }
};

int main(int argc, char **argv) {
    rclcpp::init(argc, argv);

    auto node = std::make_shared<SaveImageClient>();
    rclcpp::spin(node);

    rclcpp::shutdown();
    return 0;
}
