#include <memory>
#include <string>
#include <cstdlib>
#include <algorithm>
#include "rclcpp/rclcpp.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "vision_msgs/msg/bounding_box2_d.hpp"
#include "std_msgs/msg/header.hpp"
#include <nlohmann/json.hpp>

struct TopicConfig {
    std::string subscriber_topic;
    std::string publisher_topic;
};

std::string sanitize_topic_key(const std::string& topic_key) {
    // Add make87_ prefix and sanitize hyphens to underscores
    std::string sanitized_topic = "make87_" + topic_key;
    std::replace(sanitized_topic.begin(), sanitized_topic.end(), '-', '_');
    return sanitized_topic;
}

TopicConfig get_topic_config() {
    const char* config_env = std::getenv("MAKE87_CONFIG");
    const std::string default_sub_topic = "camera/image_raw";
    const std::string default_pub_topic = "bounding_boxes";

    if (!config_env) {
        RCLCPP_INFO(rclcpp::get_logger("dfine"), "MAKE87_CONFIG not found, using default topics");
        return {default_sub_topic, default_pub_topic};
    }

    try {
        auto config = nlohmann::json::parse(config_env);
        
        std::string subscriber_topic = default_sub_topic;
        std::string publisher_topic = default_pub_topic;

        // Navigate to interfaces.ros.subscribers.image_subscriber.topic_key
        if (config.contains("interfaces") &&
            config["interfaces"].contains("ros") &&
            config["interfaces"]["ros"].contains("subscribers") &&
            config["interfaces"]["ros"]["subscribers"].contains("image_subscriber") &&
            config["interfaces"]["ros"]["subscribers"]["image_subscriber"].contains("topic_key")) {
            
            std::string topic_key = config["interfaces"]["ros"]["subscribers"]["image_subscriber"]["topic_key"];
            subscriber_topic = sanitize_topic_key(topic_key);
            
            RCLCPP_INFO(rclcpp::get_logger("dfine"), "Extracted subscriber topic_key from MAKE87_CONFIG: %s, sanitized: %s",
                        topic_key.c_str(), subscriber_topic.c_str());
        }

        // Navigate to interfaces.ros.publishers.bounding_box_publisher.topic_key  
        if (config.contains("interfaces") &&
            config["interfaces"].contains("ros") &&
            config["interfaces"]["ros"].contains("publishers") &&
            config["interfaces"]["ros"]["publishers"].contains("bounding_box_publisher") &&
            config["interfaces"]["ros"]["publishers"]["bounding_box_publisher"].contains("topic_key")) {
            
            std::string topic_key = config["interfaces"]["ros"]["publishers"]["bounding_box_publisher"]["topic_key"];
            publisher_topic = sanitize_topic_key(topic_key);
            
            RCLCPP_INFO(rclcpp::get_logger("dfine"), "Extracted publisher topic_key from MAKE87_CONFIG: %s, sanitized: %s",
                        topic_key.c_str(), publisher_topic.c_str());
        }

        RCLCPP_INFO(rclcpp::get_logger("dfine"), "Using topics from MAKE87_CONFIG - subscriber: %s, publisher: %s",
                    subscriber_topic.c_str(), publisher_topic.c_str());
        return {subscriber_topic, publisher_topic};

    } catch (const nlohmann::json::exception& e) {
        RCLCPP_ERROR(rclcpp::get_logger("dfine"), "Error parsing MAKE87_CONFIG JSON: %s, using defaults", e.what());
        return {default_sub_topic, default_pub_topic};
    }
}

class DfineNode : public rclcpp::Node {
public:
  DfineNode() : rclcpp::Node("dfine_node") {
    // Get topic configuration
    TopicConfig config = get_topic_config();
    
    // Setup subscriber for Image messages
    image_sub_ = this->create_subscription<sensor_msgs::msg::Image>(
      config.subscriber_topic, 10, 
      std::bind(&DfineNode::image_callback, this, std::placeholders::_1));
    
    // Setup publisher for BoundingBox2D
    bounding_box_pub_ = this->create_publisher<vision_msgs::msg::BoundingBox2D>(config.publisher_topic, 10);

    RCLCPP_INFO(this->get_logger(), "ros2-dfine started; subscribing to '%s' and publishing to '%s'",
                config.subscriber_topic.c_str(), config.publisher_topic.c_str());
  }

private:
  void image_callback(const sensor_msgs::msg::Image::SharedPtr msg) {
    RCLCPP_DEBUG(this->get_logger(), "Received sensor_msgs/msg/Image: encoding=%s, width=%d, height=%d",
                msg->encoding.c_str(), msg->width, msg->height);

    // Only process RGB8 encoding
    if (msg->encoding != "rgb8") {
      RCLCPP_WARN(this->get_logger(), "Unsupported encoding: %s. Only rgb8 is supported.", msg->encoding.c_str());
      return;
    }

    // Publish dummy BoundingBox2D data
    publish_dummy_bounding_box(msg->header);
  }

  void publish_dummy_bounding_box(const std_msgs::msg::Header& header) {
    auto bbox_msg = vision_msgs::msg::BoundingBox2D();
    
    // BoundingBox2D doesn't have a header field in this version
    // Create dummy bounding box data using correct field hierarchy
    bbox_msg.center.position.x = 320.0;  // Center X (assuming 640x480 image)
    bbox_msg.center.position.y = 240.0;  // Center Y
    bbox_msg.center.theta = 0.0;  // No rotation
    
    bbox_msg.size_x = 100.0;  // Width
    bbox_msg.size_y = 80.0;   // Height
    
    // Publish the bounding box
    bounding_box_pub_->publish(bbox_msg);
    
    RCLCPP_DEBUG(this->get_logger(), "Published dummy BoundingBox2D: center=(%.1f, %.1f), size=(%.1f, %.1f)",
                bbox_msg.center.position.x, bbox_msg.center.position.y, bbox_msg.size_x, bbox_msg.size_y);
  }

  rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr image_sub_;
  rclcpp::Publisher<vision_msgs::msg::BoundingBox2D>::SharedPtr bounding_box_pub_;
};

int main(int argc, char* argv[]) {
  rclcpp::init(argc, argv);
  rclcpp::spin(std::make_shared<DfineNode>());
  rclcpp::shutdown();
  return 0;
}