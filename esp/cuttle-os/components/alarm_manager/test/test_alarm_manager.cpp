#include "freertos/FreeRTOS.h" // IWYU pragma: keep

#include <atomic>
#include <optional>

#include "freertos/task.h"

#include "alarm_manager.hpp"
#include "unity.h"

// Mock restart implementation.
static std::atomic<bool> g_restarted{false};
static void fake_restart() { g_restarted.store(true); }

// Reusable AlarmManager for setup and teardowns.
static std::optional<AlarmManager> mgr;

void setUp(void)
{
    g_restarted.store(false);
    mgr.emplace();
    mgr->set_restart_handler(fake_restart);
}

void tearDown(void) { mgr.reset(); }

TEST_CASE("Low voltage transitions and recovery", "[alarm]")
{
    AlarmManager mgr;
    mgr.set_restart_handler(fake_restart);
    mgr.alarm_period = 200'000;
    mgr.auto_restart = 1'000'000;
    TEST_ASSERT_EQUAL(ESP_OK, mgr.init());

    TEST_ASSERT_EQUAL(ESP_OK, mgr.low_voltage());
    TEST_ASSERT_EQUAL(AlarmManager::State::LowVoltage, mgr.get_state());
    TEST_ASSERT_EQUAL(1, mgr.get_count());

    TEST_ASSERT_EQUAL(ESP_OK, mgr.recovery_voltage());
    TEST_ASSERT_EQUAL(AlarmManager::State::Normal, mgr.get_state());
}

TEST_CASE("user_alarm restarts active transient timer, network_failure does not", "[alarm]")
{
    AlarmManager mgr;
    mgr.set_restart_handler(fake_restart);
    mgr.alarm_period = 300'000;
    mgr.auto_restart = 2'000'000;
    TEST_ASSERT_EQUAL(ESP_OK, mgr.init());

    // Start transient alarm (300 ms)
    TEST_ASSERT_EQUAL(ESP_OK, mgr.network_failure());
    vTaskDelay(pdMS_TO_TICKS(150));

    // user_alarm should reset the 300 ms timer
    TEST_ASSERT_EQUAL(ESP_OK, mgr.user_alarm());
    vTaskDelay(pdMS_TO_TICKS(200)); // 350 ms total, but only 200 ms since reset
    TEST_ASSERT_EQUAL(AlarmManager::State::Transient, mgr.get_state());

    // Wait for the reset timer to expire
    vTaskDelay(pdMS_TO_TICKS(150));
    TEST_ASSERT_EQUAL(AlarmManager::State::Normal, mgr.get_state());
}

TEST_CASE("AutoRestart fires if alarm persists", "[alarm]")
{
    g_restarted.store(false);
    AlarmManager mgr;
    mgr.set_restart_handler(fake_restart);
    mgr.alarm_period = 1'000'000;
    mgr.auto_restart = 200'000;
    TEST_ASSERT_EQUAL(ESP_OK, mgr.init());

    TEST_ASSERT_EQUAL(ESP_OK, mgr.low_voltage());
    vTaskDelay(pdMS_TO_TICKS(250));
    TEST_ASSERT_TRUE(g_restarted.load());
}
