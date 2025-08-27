#include <memory>
#include <string>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include <cmath>
#include "rclcpp/rclcpp.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "vision_msgs/msg/bounding_box2_d.hpp"
#include "std_msgs/msg/header.hpp"
#include <nlohmann/json.hpp>
#include <onnxruntime_cxx_api.h>

struct TopicConfig {
    std::string subscriber_topic;
    std::string publisher_topic;
};

struct Detection {
    float x, y, width, height;
    float confidence;
    int class_id;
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
    
    // Initialize ONNX Runtime
    initialize_onnx_runtime();
    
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
  void initialize_onnx_runtime() {
    try {
      // Initialize ONNX Runtime environment
      env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "dfine");
      
      // Configure session options
      session_options_.SetIntraOpNumThreads(1);
      session_options_.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);
      
      // Try to load model from environment variable or use default path
      const char* model_path_env = std::getenv("ONNX_MODEL_PATH");
      std::string model_path = model_path_env ? model_path_env : "/model/model.onnx";
      
      RCLCPP_INFO(this->get_logger(), "Attempting to load DFine ONNX model from: %s", model_path.c_str());
      
      // Load the actual DFine model
      session_ = std::make_unique<Ort::Session>(*env_, model_path.c_str(), session_options_);
      
      // DFine model configuration - read from environment or use defaults
      const char* width_env = std::getenv("INPUT_WIDTH");
      const char* height_env = std::getenv("INPUT_HEIGHT");
      const char* conf_env = std::getenv("CONFIDENCE_THRESHOLD");
      const char* nms_env = std::getenv("NMS_THRESHOLD");
      
      input_width_ = width_env ? std::atoi(width_env) : 640;
      input_height_ = height_env ? std::atoi(height_env) : 640;
      confidence_threshold_ = conf_env ? std::atof(conf_env) : 0.5f;
      nms_threshold_ = nms_env ? std::atof(nms_env) : 0.4f;
      
      RCLCPP_INFO(this->get_logger(), "DFine model config: %dx%d input, conf=%.2f, nms=%.2f", 
                  input_width_, input_height_, confidence_threshold_, nms_threshold_);
      
      // Initialize memory info for CPU
      memory_info_ = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
      
      // Get model input/output info
      size_t num_input_nodes = session_->GetInputCount();
      size_t num_output_nodes = session_->GetOutputCount();
      
      RCLCPP_INFO(this->get_logger(), "DFine model loaded successfully");
      RCLCPP_INFO(this->get_logger(), "Model has %zu input(s) and %zu output(s)", num_input_nodes, num_output_nodes);
      
      model_loaded_ = true;
      
    } catch (const Ort::Exception& e) {
      RCLCPP_ERROR(this->get_logger(), "Failed to initialize ONNX Runtime: %s", e.what());
      model_loaded_ = false;
    } catch (const std::exception& e) {
      RCLCPP_ERROR(this->get_logger(), "Failed to load model: %s", e.what());
      model_loaded_ = false;
    }
  }

  std::vector<float> preprocess_image(const sensor_msgs::msg::Image::SharedPtr& msg) {
    // Convert RGB8 image to float32 tensor for ONNX model
    const int channels = 3;
    const size_t input_tensor_size = input_width_ * input_height_ * channels;
    std::vector<float> input_tensor_values(input_tensor_size);
    
    // Calculate scaling factors
    float scale_x = static_cast<float>(input_width_) / static_cast<float>(msg->width);
    float scale_y = static_cast<float>(input_height_) / static_cast<float>(msg->height);
    
    // Resize and normalize image (0-1 range)
    for (int y = 0; y < input_height_; ++y) {
      for (int x = 0; x < input_width_; ++x) {
        // Map input coordinates to original image coordinates
        int orig_x = static_cast<int>(x / scale_x);
        int orig_y = static_cast<int>(y / scale_y);
        
        // Clamp to image bounds
        orig_x = std::min(orig_x, static_cast<int>(msg->width) - 1);
        orig_y = std::min(orig_y, static_cast<int>(msg->height) - 1);
        
        // Get pixel values (RGB8 format)
        const uint8_t* pixel = &msg->data[(orig_y * msg->width + orig_x) * 3];
        
        // Store in CHW format (channels first) and normalize to [0,1]
        int base_idx = y * input_width_ + x;
        input_tensor_values[base_idx] = pixel[0] / 255.0f;                          // R channel
        input_tensor_values[input_tensor_size / 3 + base_idx] = pixel[1] / 255.0f;  // G channel
        input_tensor_values[2 * input_tensor_size / 3 + base_idx] = pixel[2] / 255.0f; // B channel
      }
    }
    
    return input_tensor_values;
  }

  std::vector<Detection> run_inference(const std::vector<float>& input_tensor_values) {
    std::vector<Detection> detections;
    
    if (!model_loaded_) {
      RCLCPP_WARN(this->get_logger(), "Model not loaded, skipping inference");
      return detections;
    }
    
    try {
      // Create input tensor for DFine model
      const std::vector<int64_t> input_shape{1, 3, input_height_, input_width_};
      Ort::Value input_tensor = Ort::Value::CreateTensor<float>(
        memory_info_, const_cast<float*>(input_tensor_values.data()), 
        input_tensor_values.size(), input_shape.data(), input_shape.size());
      
      // Get input and output names from the model
      Ort::AllocatorWithDefaultOptions allocator;
      auto input_name = session_->GetInputNameAllocated(0, allocator);
      auto output_name = session_->GetOutputNameAllocated(0, allocator);
      
      const char* input_names[] = {input_name.get()};
      const char* output_names[] = {output_name.get()};
      
      // Run inference on DFine model
      auto output_tensors = session_->Run(Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1);
      
      // Process output tensor
      float* output_data = output_tensors[0].GetTensorMutableData<float>();
      auto output_shape = output_tensors[0].GetTensorTypeAndShapeInfo().GetShape();
      
      RCLCPP_DEBUG(this->get_logger(), "DFine model output shape: [%ld, %ld, %ld]", 
                   output_shape[0], output_shape[1], output_shape[2]);
      
      // Post-process DFine detections
      detections = post_process_detections(output_data, output_shape);
      
    } catch (const Ort::Exception& e) {
      RCLCPP_ERROR(this->get_logger(), "DFine inference failed: %s", e.what());
    } catch (const std::exception& e) {
      RCLCPP_ERROR(this->get_logger(), "Inference error: %s", e.what());
    }
    
    return detections;
  }

  std::vector<Detection> post_process_detections(float* output_data, const std::vector<int64_t>& output_shape) {
    std::vector<Detection> detections;
    
    // DFine output format: typically [batch_size, num_detections, 6]
    // where 6 = [x1, y1, x2, y2, confidence, class_id]
    // or [batch_size, num_detections, num_classes + 4] for multi-class
    if (output_shape.size() != 3 || output_shape[2] < 6) {
      RCLCPP_WARN(this->get_logger(), "Unexpected DFine output shape for post-processing: [%ld, %ld, %ld]", 
                  output_shape[0], output_shape[1], output_shape[2]);
      return detections;
    }
    
    int num_detections = output_shape[1];
    int detection_size = output_shape[2];
    
    // Scale factors to convert from model coordinate space to image coordinate space
    float scale_x = static_cast<float>(input_width_);
    float scale_y = static_cast<float>(input_height_);
    
    for (int i = 0; i < num_detections; ++i) {
      float* detection = &output_data[i * detection_size];
      
      if (detection_size == 6) {
        // Format: [x1, y1, x2, y2, confidence, class_id]
        float x1 = detection[0] * scale_x;
        float y1 = detection[1] * scale_y;
        float x2 = detection[2] * scale_x;
        float y2 = detection[3] * scale_y;
        float confidence = detection[4];
        int class_id = static_cast<int>(detection[5]);
        
        // Filter by confidence threshold
        if (confidence > confidence_threshold_) {
          Detection det;
          det.x = x1;
          det.y = y1;
          det.width = x2 - x1;
          det.height = y2 - y1;
          det.confidence = confidence;
          det.class_id = class_id;
          
          detections.push_back(det);
        }
      } else {
        // Multi-class format: [x1, y1, x2, y2, class_scores...]
        float x1 = detection[0] * scale_x;
        float y1 = detection[1] * scale_y;
        float x2 = detection[2] * scale_x;
        float y2 = detection[3] * scale_y;
        
        // Find best class
        float max_class_score = 0.0f;
        int best_class_id = -1;
        for (int j = 4; j < detection_size; ++j) {
          if (detection[j] > max_class_score) {
            max_class_score = detection[j];
            best_class_id = j - 4;
          }
        }
        
        // Filter by confidence threshold
        if (max_class_score > confidence_threshold_) {
          Detection det;
          det.x = x1;
          det.y = y1;
          det.width = x2 - x1;
          det.height = y2 - y1;
          det.confidence = max_class_score;
          det.class_id = best_class_id;
          
          detections.push_back(det);
        }
      }
    }
    
    // Apply Non-Maximum Suppression
    detections = apply_nms(detections);
    
    RCLCPP_DEBUG(this->get_logger(), "Post-processing found %zu detections after NMS", detections.size());
    
    return detections;
  }

  std::vector<Detection> apply_nms(std::vector<Detection>& detections) {
    // Sort detections by confidence in descending order
    std::sort(detections.begin(), detections.end(), 
              [](const Detection& a, const Detection& b) {
                return a.confidence > b.confidence;
              });
    
    std::vector<Detection> nms_detections;
    std::vector<bool> suppressed(detections.size(), false);
    
    for (size_t i = 0; i < detections.size(); ++i) {
      if (suppressed[i]) continue;
      
      nms_detections.push_back(detections[i]);
      
      // Suppress overlapping detections
      for (size_t j = i + 1; j < detections.size(); ++j) {
        if (suppressed[j]) continue;
        
        float iou = calculate_iou(detections[i], detections[j]);
        if (iou > nms_threshold_) {
          suppressed[j] = true;
        }
      }
    }
    
    return nms_detections;
  }

  float calculate_iou(const Detection& a, const Detection& b) {
    float left = std::max(a.x, b.x);
    float top = std::max(a.y, b.y);
    float right = std::min(a.x + a.width, b.x + b.width);
    float bottom = std::min(a.y + a.height, b.y + b.height);
    
    if (left >= right || top >= bottom) {
      return 0.0f;
    }
    
    float intersection_area = (right - left) * (bottom - top);
    float union_area = a.width * a.height + b.width * b.height - intersection_area;
    
    return union_area > 0.0f ? intersection_area / union_area : 0.0f;
  }

  void image_callback(const sensor_msgs::msg::Image::SharedPtr msg) {
    RCLCPP_DEBUG(this->get_logger(), "Received sensor_msgs/msg/Image: encoding=%s, width=%d, height=%d",
                msg->encoding.c_str(), msg->width, msg->height);

    // Only process RGB8 encoding
    if (msg->encoding != "rgb8") {
      RCLCPP_WARN(this->get_logger(), "Unsupported encoding: %s. Only rgb8 is supported.", msg->encoding.c_str());
      return;
    }

    try {
      // Preprocess image
      std::vector<float> input_tensor = preprocess_image(msg);
      
      // Run inference
      std::vector<Detection> detections = run_inference(input_tensor);
      
      // Publish detections
      publish_detections(detections, msg->header);
      
      RCLCPP_DEBUG(this->get_logger(), "Processed image and found %zu detections", detections.size());
      
    } catch (const std::exception& e) {
      RCLCPP_ERROR(this->get_logger(), "Error processing image: %s", e.what());
    }
  }

  void publish_detections(const std::vector<Detection>& detections, const std_msgs::msg::Header& header) {
    // For now, publish the first detection as a single BoundingBox2D
    // In a real scenario, you might want to publish all detections or use a different message type
    if (!detections.empty()) {
      const Detection& det = detections[0];
      
      auto bbox_msg = vision_msgs::msg::BoundingBox2D();
      
      // Convert from top-left corner format to center format
      bbox_msg.center.position.x = det.x + det.width / 2.0;
      bbox_msg.center.position.y = det.y + det.height / 2.0;
      bbox_msg.center.theta = 0.0;  // No rotation
      
      bbox_msg.size_x = det.width;
      bbox_msg.size_y = det.height;
      
      // Publish the bounding box
      bounding_box_pub_->publish(bbox_msg);
      
      RCLCPP_INFO(this->get_logger(), "Published detection: center=(%.1f, %.1f), size=(%.1f, %.1f), confidence=%.2f, class=%d",
                  bbox_msg.center.position.x, bbox_msg.center.position.y, 
                  bbox_msg.size_x, bbox_msg.size_y, det.confidence, det.class_id);
    } else {
      RCLCPP_DEBUG(this->get_logger(), "No detections found");
    }
  }

  // ROS2 members
  rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr image_sub_;
  rclcpp::Publisher<vision_msgs::msg::BoundingBox2D>::SharedPtr bounding_box_pub_;
  
  // ONNX Runtime members
  std::unique_ptr<Ort::Env> env_;
  std::unique_ptr<Ort::Session> session_;
  Ort::SessionOptions session_options_;
  Ort::MemoryInfo memory_info_{nullptr};
  
  // Model configuration
  bool model_loaded_ = false;
  int input_width_ = 640;
  int input_height_ = 640;
  float confidence_threshold_ = 0.5f;
  float nms_threshold_ = 0.4f;
};

int main(int argc, char* argv[]) {
  rclcpp::init(argc, argv);
  rclcpp::spin(std::make_shared<DfineNode>());
  rclcpp::shutdown();
  return 0;
}