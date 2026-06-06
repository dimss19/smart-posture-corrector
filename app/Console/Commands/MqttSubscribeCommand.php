<?php

namespace App\Console\Commands;

use Illuminate\Console\Command;
use PhpMqtt\Client\MqttClient;
use PhpMqtt\Client\ConnectionSettings;
use App\Models\Device;
use App\Models\PostureReading;
use App\Models\MonitoringSession;

class MqttSubscribeCommand extends Command
{
    protected $signature = 'mqtt:subscribe';
    protected $description = 'Subscribe to MQTT topics for sensor data';

    public function handle()
    {
        $config = config('mqtt');

        $connectionSettings = (new ConnectionSettings)
            ->setUsername($config['username'])
            ->setPassword($config['password'])
            ->setKeepAliveInterval($config['keep_alive'])
            ->setConnectTimeout(10);

        $mqtt = new MqttClient(
            $config['host'],
            $config['port'],
            $config['client_id']
        );

        try {
            $mqtt->connect($connectionSettings, $config['clean_session']);
            $this->info('Connected to MQTT Broker at ' . $config['host']);

            // Subscribe ke topic sensor
            $mqtt->subscribe('smartposture/sensor/#', function (string $topic, string $message) {
                $data = json_decode($message, true);

                if (!$data || !isset($data['device_id'])) {
                    $this->warn("Payload tidak valid: {$message}");
                    return;
                }

                // Cari device berdasarkan device_id dari payload
                $device = Device::where('device_id', $data['device_id'])->first();

                // Jika device tidak ada, buat otomatis
                if (!$device) {
                    // Tentukan type berdasarkan device_id
                    $type = str_contains($data['device_id'], 'SENSOR-B') ? 'sensor_b' : 'sensor_a';
                    $device = Device::create([
                        'device_id' => $data['device_id'],
                        'name' => 'MQTT Device ' . substr($data['device_id'], -3),
                        'type' => $type,
                        'is_online' => true,
                        'last_seen_at' => now(),
                    ]);
                }

                // Update device online status
                $device->update(['is_online' => true, 'last_seen_at' => now()]);

                $session = MonitoringSession::ensureActive();

                // Map status dari ESP v4.0 (BAIK/BURUK/TRIGGERED) ke DB enum (good/warning/bad)
                $espStatus = strtoupper($data['status'] ?? 'BAIK');
                $statusMap = [
                    'BAIK' => 'good',
                    'BURUK' => 'bad',
                    'TRIGGERED' => 'bad',
                ];
                $status = $statusMap[$espStatus] ?? 'good';

                // Deviation dari ESP (sudut penyimpangan dari baseline)
                $deviation = $data['deviation'] ?? 0;

                // Fallback: jika deviation tidak ada, hitung dari pitch+roll
                if (!isset($data['deviation'])) {
                    $deviation = abs($data['pitch']) + abs($data['roll']);
                }

                // Warning threshold: deviation 10-15°
                if ($status === 'good' && abs($deviation) > 10) {
                    $status = 'warning';
                }

                PostureReading::create([
                    'session_id' => $session->id,
                    'device_id' => $device->id,
                    'pitch' => $data['pitch'],
                    'roll' => $data['roll'],
                    'yaw' => $data['yaw'] ?? 0,
                    'deviation' => $deviation,
                    'status' => $status,
                    'timer_state' => $data['timer_state'] ?? null,
                    'recorded_at' => now(),
                ]);

                $timerLabel = $data['timer_state'] ?? '-';
                $this->info("[{$topic}] {$data['device_id']} → DB: dev={$deviation}° status={$status} timer={$timerLabel}");
            }, 1);

            // Subscribe ke heartbeat
            $mqtt->subscribe('smartposture/heartbeat', function (string $topic, string $message) {
                $data = json_decode($message, true);
                if (isset($data['device_id'])) {
                    Device::where('device_id', $data['device_id'])->update([
                        'is_online' => true,
                        'last_seen_at' => now()
                    ]);
                    $this->info(" Heartbeat Update DB: {$data['device_id']}");
                }
            }, 0);

            $this->info('Listening for messages...');

            // Loop terus menerus
            $mqtt->loop(true);

        } catch (\Exception $e) {
            $this->error(' Failed to connect to MQTT broker: ' . $e->getMessage());
            return 1;
        }

        return 0;
    }
}
