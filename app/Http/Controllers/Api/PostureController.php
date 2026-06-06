<?php

namespace App\Http\Controllers\Api;

use App\Http\Controllers\Controller;
use App\Models\Device;
use App\Models\Patient;
use App\Models\MonitoringSession;
use App\Models\PostureReading;
use App\Models\Alert;
use App\Models\DailySummary;
use Illuminate\Http\Request;
use Carbon\Carbon;
use PhpMqtt\Client\MqttClient;
use PhpMqtt\Client\ConnectionSettings;

class PostureController extends Controller
{
    // ==========================================
    // DEVICE ENDPOINTS
    // ==========================================

    /**
     * GET /api/devices — List all devices
     */
    public function getDevices()
    {
        $devices = Device::orderBy('created_at', 'desc')->get();
        return response()->json(['devices' => $devices]);
    }

    /**
     * POST /api/devices — Register a new device
     * Body: { device_id, name, type, location }
     */
    public function createDevice(Request $request)
    {
        $request->validate([
            'device_id' => 'required|string|unique:devices,device_id',
            'name' => 'required|string|max:255',
            'type' => 'in:sensor_a,sensor_b',
            'location' => 'nullable|string|max:255',
        ]);

        $device = Device::create([
            'device_id' => $request->device_id,
            'name' => $request->name,
            'type' => $request->type ?? 'sensor_a',
            'location' => $request->location,
            'is_online' => true,
            'last_seen_at' => now(),
        ]);

        return response()->json(['device' => $device], 201);
    }

    /**
     * POST /api/devices/{device_id}/heartbeat — Update device online status
     */
    public function deviceHeartbeat($deviceId)
    {
        $device = Device::where('device_id', $deviceId)->firstOrFail();
        $device->update([
            'is_online' => true,
            'last_seen_at' => now(),
        ]);

        return response()->json(['message' => 'Heartbeat received', 'device' => $device]);
    }

    // ==========================================
    // PATIENT ENDPOINTS
    // ==========================================

    /**
     * GET /api/patients — List all patients
     */
    public function getPatients()
    {
        $patients = Patient::orderBy('created_at', 'desc')->get();
        return response()->json(['patients' => $patients]);
    }

    /**
     * POST /api/patients — Create a new patient
     * Body: { name, email, birth_date?, gender?, medical_notes? }
     */
    public function createPatient(Request $request)
    {
        $request->validate([
            'name' => 'required|string|max:255',
            'email' => 'required|email|unique:patients,email',
            'birth_date' => 'nullable|date',
            'gender' => 'nullable|in:male,female,other',
            'medical_notes' => 'nullable|string',
        ]);

        $patient = Patient::create($request->only([
            'name',
            'email',
            'birth_date',
            'gender',
            'medical_notes'
        ]));

        return response()->json(['patient' => $patient], 201);
    }

    // ==========================================
    // SESSION ENDPOINTS
    // ==========================================

    /**
     * POST /api/sessions/start — Start a monitoring session
     * Body: { patient_id, device_a_id?, device_b_id? }
     */
    public function startSession(Request $request)
    {
        $request->validate([
            'patient_id' => 'required|exists:patients,id',
            'device_a_id' => 'nullable|exists:devices,id',
            'device_b_id' => 'nullable|exists:devices,id',
        ]);

        $session = MonitoringSession::create([
            'patient_id' => $request->patient_id,
            'device_a_id' => $request->device_a_id,
            'device_b_id' => $request->device_b_id,
            'started_at' => now(),
        ]);

        return response()->json(['session' => $session], 201);
    }

    /**
     * POST /api/sessions/{id}/end — End a monitoring session
     */
    public function endSession($id)
    {
        $session = MonitoringSession::findOrFail($id);

        $startedAt = Carbon::parse($session->started_at);
        $duration = $startedAt->diffInMinutes(now());

        // Calculate average score from readings
        $avgScore = $session->readings()->avg('score');

        $session->update([
            'ended_at' => now(),
            'duration_minutes' => $duration,
            'avg_score' => $avgScore,
            'alert_count' => $session->alerts()->count(),
        ]);

        return response()->json(['session' => $session->fresh()]);
    }

    /**
     * GET /api/sessions — List sessions (optionally filter by patient_id)
     */
    public function getSessions(Request $request)
    {
        $query = MonitoringSession::with(['patient', 'deviceA', 'deviceB'])
            ->orderBy('started_at', 'desc');

        if ($request->has('patient_id')) {
            $query->where('patient_id', $request->patient_id);
        }

        $sessions = $query->paginate(20);
        return response()->json($sessions);
    }

    // ==========================================
    // POSTURE READING ENDPOINTS (SENSOR DATA)
    // ==========================================

    /**
     * POST /api/readings — Store sensor reading from ESP32
     * Body: { session_id, device_id, pitch, roll, yaw?, score?, status? }
     */
    public function storeReading(Request $request)
    {
        $request->validate([
            'session_id' => 'required|exists:monitoring_sessions,id',
            'device_id' => 'required|exists:devices,id',
            'pitch' => 'required|numeric',
            'roll' => 'required|numeric',
            'yaw' => 'nullable|numeric',
            'score' => 'nullable|integer|min:0|max:100',
            'status' => 'nullable|in:good,warning,bad',
        ]);

        // Auto-determine status based on angle if not provided
        $angle = abs($request->pitch) + abs($request->roll);
        $status = $request->status ?? ($angle <= 25 ? 'good' : ($angle <= 40 ? 'warning' : 'bad'));

        $reading = PostureReading::create([
            'session_id' => $request->session_id,
            'device_id' => $request->device_id,
            'pitch' => $request->pitch,
            'roll' => $request->roll,
            'yaw' => $request->yaw,
            'score' => $request->score,
            'status' => $status,
            'recorded_at' => now(),
        ]);

        // Update device last_seen
        Device::where('id', $request->device_id)->update([
            'is_online' => true,
            'last_seen_at' => now(),
        ]);

        return response()->json(['reading' => $reading], 201);
    }

    /**
     * POST /api/readings/bulk — Store multiple readings at once
     * Body: { readings: [{ session_id, device_id, pitch, roll, yaw?, score?, status? }, ...] }
     */
    public function storeBulkReadings(Request $request)
    {
        $request->validate([
            'readings' => 'required|array|min:1',
            'readings.*.session_id' => 'required|exists:monitoring_sessions,id',
            'readings.*.device_id' => 'required|exists:devices,id',
            'readings.*.pitch' => 'required|numeric',
            'readings.*.roll' => 'required|numeric',
            'readings.*.yaw' => 'nullable|numeric',
            'readings.*.score' => 'nullable|integer',
            'readings.*.status' => 'nullable|in:good,warning,bad',
        ]);

        $created = [];
        foreach ($request->readings as $data) {
            $angle = abs($data['pitch']) + abs($data['roll']);
            $status = $data['status'] ?? ($angle <= 25 ? 'good' : ($angle <= 40 ? 'warning' : 'bad'));

            $created[] = PostureReading::create([
                'session_id' => $data['session_id'],
                'device_id' => $data['device_id'],
                'pitch' => $data['pitch'],
                'roll' => $data['roll'],
                'yaw' => $data['yaw'] ?? null,
                'score' => $data['score'] ?? null,
                'status' => $status,
                'recorded_at' => now(),
            ]);
        }

        return response()->json([
            'message' => count($created) . ' readings stored',
            'readings' => $created,
        ], 201);
    }

    /**
     * GET /api/readings — Get readings (filter by session_id, device_id)
     */
    public function getReadings(Request $request)
    {
        $query = PostureReading::with(['device'])
            ->orderBy('recorded_at', 'desc');

        if ($request->has('session_id')) {
            $query->where('session_id', $request->session_id);
        }
        if ($request->has('device_id')) {
            $query->where('device_id', $request->device_id);
        }

        $readings = $query->paginate(50);
        return response()->json($readings);
    }

    // ==========================================
    // ALERT ENDPOINTS
    // ==========================================

    /**
     * POST /api/alerts — Create an alert
     * Body: { session_id, device_id, type?, title, message }
     */
    public function createAlert(Request $request)
    {
        $request->validate([
            'session_id' => 'required|exists:monitoring_sessions,id',
            'device_id' => 'required|exists:devices,id',
            'type' => 'nullable|in:warn,amber,info',
            'title' => 'required|string|max:255',
            'message' => 'required|string',
        ]);

        $alert = Alert::create([
            'session_id' => $request->session_id,
            'device_id' => $request->device_id,
            'type' => $request->type ?? 'warn',
            'title' => $request->title,
            'message' => $request->message,
            'triggered_at' => now(),
        ]);

        return response()->json(['alert' => $alert], 201);
    }

    /**
     * GET /api/alerts — Get alerts
     */
    public function getAlerts(Request $request)
    {
        $query = Alert::with(['device'])->orderBy('triggered_at', 'desc');

        if ($request->has('session_id')) {
            $query->where('session_id', $request->session_id);
        }

        $alerts = $query->paginate(20);
        return response()->json($alerts);
    }

    // ==========================================
    // DASHBOARD / SUMMARY ENDPOINTS
    // ==========================================

    /**
     * GET /api/dashboard/summary — Get overview data for the dashboard
     */
    public function getDashboardSummary(Request $request)
    {
        $activeSession = MonitoringSession::ensureActive();
        $today = Carbon::today();

        // Today's sessions
        $todaySessions = MonitoringSession::whereDate('started_at', $today)->get();

        // Today's readings
        $todayReadings = PostureReading::whereDate('recorded_at', $today)
            ->orderBy('recorded_at', 'asc')
            ->get();

        // Calculate durations (assuming ~2 seconds per reading)
        $goodCount = $todayReadings->where('status', 'good')->count();
        $badCount = $todayReadings->whereIn('status', ['warning', 'bad'])->count();
        $intervalSeconds = 2;

        // Latest reading per device
        $latestReadings = PostureReading::whereDate('recorded_at', $today)
            ->orderBy('recorded_at', 'desc')
            ->get()
            ->unique('device_id')
            ->values();

        // Devices status
        $devices = Device::all();

        // Separate readings by device for chart data
        $readingsByDevice = $todayReadings->groupBy('device_id');

        $formatChartData = function ($readings) {
            if (!$readings) return collect([]);
            return $readings->take(-30)->values()->map(function ($r, $index) {
                // Gunakan deviation dari ESP jika ada, fallback ke abs(pitch)+abs(roll)
                $angle = $r->deviation !== null ? round(abs($r->deviation), 1) : round(abs($r->pitch) + abs($r->roll), 1);
                return [
                    'time' => Carbon::parse($r->recorded_at)->format('H:i:s'),
                    'label' => Carbon::parse($r->recorded_at)->format('H:i:s'),
                    'recorded_at' => $r->recorded_at,
                    'angle' => $angle,
                    'deviation' => $r->deviation,
                    'status' => $r->status,
                    'timer_state' => $r->timer_state,
                ];
            })->values();
        };

        // Map chart data to match angle display: top = same device as current_angle, bottom = same device as bottom_angle
        $topDeviceId = $latestReadings->first()?->device_id;
        $bottomDeviceId = $latestReadings->count() > 1 ? $latestReadings[1]->device_id : null;

        $chartDataTop = $topDeviceId && isset($readingsByDevice[$topDeviceId])
            ? $formatChartData($readingsByDevice[$topDeviceId])
            : collect([]);
        $chartDataBottom = $bottomDeviceId && isset($readingsByDevice[$bottomDeviceId])
            ? $formatChartData($readingsByDevice[$bottomDeviceId])
            : collect([]);

        // Weekly chart data (alerts count per day for the last 7 days)
        $lastWeek = Carbon::today()->subDays(6);
        $alertsByDay = Alert::where('triggered_at', '>=', $lastWeek)
            ->selectRaw('DATE(triggered_at) as date, count(*) as count')
            ->groupBy('date')
            ->pluck('count', 'date');

        $weeklyChart = [];
        for ($i = 6; $i >= 0; $i--) {
            $dateObj = Carbon::today()->subDays($i);
            $weeklyChart[] = [
                'name' => substr($dateObj->format('D'), 0, 1), // M, T, W, T, F, S, S
                'uv' => $alertsByDay->get($dateObj->format('Y-m-d'), 0),
            ];
        }

        // Helper: gunakan deviation dari ESP jika tersedia
        $getAngle = fn($reading) => $reading->deviation !== null
            ? round(abs($reading->deviation), 1)
            : round(abs($reading->pitch) + abs($reading->roll), 1);

        return response()->json([
            'current_angle' => $latestReadings->first() ? $getAngle($latestReadings->first()) : 0,
            'bottom_angle' => $latestReadings->count() > 1 ? $getAngle($latestReadings[1]) : 0,
            'current_status' => $latestReadings->first()?->status ?? 'good',
            'bottom_status' => $latestReadings->count() > 1 ? $latestReadings[1]->status : 'good',
            'current_timer_state' => $latestReadings->first()?->timer_state ?? null,
            'is_online' => $devices->filter(function ($d) {
                return $d->last_seen_at && Carbon::parse($d->last_seen_at)->gt(Carbon::now()->subSeconds(15));
            })->count() > 0,
            'stats' => [
                'goodDuration' => $goodCount * $intervalSeconds,
                'badDuration' => $badCount * $intervalSeconds,
                'todaySessions' => $todaySessions->count(),
                'alertsCount' => Alert::whereDate('triggered_at', $today)->count(),
            ],
            'chart_data_top' => $chartDataTop,
            'chart_data_bottom' => $chartDataBottom,
            'weekly_chart' => $weeklyChart,
            'devices' => $devices,
            'today_sessions' => $todaySessions->count(),
            'active_session_id' => $activeSession->id,
        ]);
    }

    // ==========================================
    // VIBRATION SETTINGS (MQTT PUBLISH)
    // ==========================================

    /**
     * POST /api/vibro/settings — Send vibration settings to ESP32 via MQTT
     * Body: { trig: 0-3, mode: 0-2 }
     *   trig: 0=Instan, 1=10 detik, 2=20 detik, 3=30 detik
     *   mode: 0=Beep-beep, 1=Beep panjang, 2=Eskalasi
     */
    public function setVibroSettings(Request $request)
    {
        $request->validate([
            'trig' => 'required|integer|min:0|max:3',
            'mode' => 'required|integer|min:0|max:2',
        ]);

        // Cek jika tidak ada perangkat ESP32 yang sedang online/tersambung (terakhir terlihat <= 15 detik yang lalu)
        $anyOnline = Device::whereNotNull('last_seen_at')
            ->where('last_seen_at', '>=', Carbon::now()->subSeconds(15))
            ->exists();

        if (!$anyOnline) {
            return response()->json([
                'success' => false,
                'message' => 'Gagal mengirim: Perangkat ESP32 tidak tersambung (Offline).',
            ], 400);
        }

        $trigLabels = ['Instan', '10 detik', '20 detik', '30 detik'];
        $modeLabels = ['Beep-beep', 'Beep panjang', 'Eskalasi'];

        $trig = $request->trig;
        $mode = $request->mode;

        $payload = json_encode(['trig' => $trig, 'mode' => $mode]);

        try {
            $config = config('mqtt');

            $connectionSettings = (new ConnectionSettings)
                ->setUsername($config['username'])
                ->setPassword($config['password'])
                ->setKeepAliveInterval($config['keep_alive'])
                ->setConnectTimeout(5);

            $mqtt = new MqttClient(
                $config['host'],
                $config['port'],
                $config['client_id'] . '-publish-' . uniqid()
            );

            $mqtt->connect($connectionSettings, true);
            $mqtt->publish('smartposture/set/vibro', $payload, 1);
            $mqtt->disconnect();

            return response()->json([
                'success' => true,
                'message' => 'Setelan getaran berhasil dikirim ke perangkat',
                'data' => [
                    'trig' => $trig,
                    'trig_label' => $trigLabels[$trig],
                    'mode' => $mode,
                    'mode_label' => $modeLabels[$mode],
                ],
            ]);
        } catch (\Exception $e) {
            return response()->json([
                'success' => false,
                'message' => 'Gagal mengirim ke perangkat: ' . $e->getMessage(),
            ], 500);
        }
    }

    /**
     * GET /api/vibro/settings — Get current vibration settings labels
     */
    public function getVibroSettings()
    {
        return response()->json([
            'trig_options' => [
                ['value' => 0, 'label' => 'Instan'],
                ['value' => 1, 'label' => '10 detik'],
                ['value' => 2, 'label' => '20 detik'],
                ['value' => 3, 'label' => '30 detik'],
            ],
            'mode_options' => [
                ['value' => 0, 'label' => 'Beep-beep', 'desc' => 'Dua denyut pendek berulang'],
                ['value' => 1, 'label' => 'Beep panjang', 'desc' => 'Satu getaran panjang berulang'],
                ['value' => 2, 'label' => 'Eskalasi', 'desc' => 'Intensitas naik bertahap'],
            ],
        ]);
    }

    // ==========================================
    // TOLERANCE SETTINGS (MQTT PUBLISH)
    // ==========================================

    /**
     * POST /api/tolerance/settings — Send Cobb tolerance level to ESP32 via MQTT
     * Body: { tol: 0-2 }
     *   0=Ringan (10°), 1=Sedang (25°), 2=Berat (40°)
     */
    public function setToleranceSettings(Request $request)
    {
        $request->validate([
            'tol' => 'required|integer|min:0|max:2',
        ]);

        $anyOnline = Device::whereNotNull('last_seen_at')
            ->where('last_seen_at', '>=', Carbon::now()->subSeconds(15))
            ->exists();

        if (!$anyOnline) {
            return response()->json([
                'success' => false,
                'message' => 'Gagal mengirim: Perangkat ESP32 tidak tersambung (Offline).',
            ], 400);
        }

        $tolLabels = ['Ringan (10°–24°)', 'Sedang (25°–39°)', 'Berat (>40°)'];
        $thrBad = [10, 25, 40];
        $thrGood = [8, 20, 35];
        $tol = $request->tol;

        $payload = json_encode(['tol' => $tol]);

        try {
            $config = config('mqtt');

            $connectionSettings = (new ConnectionSettings)
                ->setUsername($config['username'])
                ->setPassword($config['password'])
                ->setKeepAliveInterval($config['keep_alive'])
                ->setConnectTimeout(5);

            $mqtt = new MqttClient(
                $config['host'],
                $config['port'],
                $config['client_id'] . '-publish-' . uniqid()
            );

            $mqtt->connect($connectionSettings, true);
            $mqtt->publish('smartposture/set/tolerance', $payload, 1);
            $mqtt->disconnect();

            return response()->json([
                'success' => true,
                'message' => 'Toleransi sudut berhasil dikirim ke perangkat',
                'data' => [
                    'tol' => $tol,
                    'tol_label' => $tolLabels[$tol],
                    'thr_bad' => $thrBad[$tol],
                    'thr_good' => $thrGood[$tol],
                ],
            ]);
        } catch (\Exception $e) {
            return response()->json([
                'success' => false,
                'message' => 'Gagal mengirim ke perangkat: ' . $e->getMessage(),
            ], 500);
        }
    }

    /**
     * GET /api/tolerance/settings — Cobb tolerance options (sync with firmware)
     */
    public function getToleranceSettings()
    {
        return response()->json([
            'options' => [
                [
                    'value' => 0,
                    'label' => 'Ringan',
                    'range' => '10°–24°',
                    'degrees' => 10,
                    'desc' => 'Pantau & fisioterapi',
                ],
                [
                    'value' => 1,
                    'label' => 'Sedang',
                    'range' => '25°–39°',
                    'degrees' => 25,
                    'desc' => 'Biasanya brace',
                ],
                [
                    'value' => 2,
                    'label' => 'Berat',
                    'range' => '>40°',
                    'degrees' => 40,
                    'desc' => 'Risiko gangguan / operasi',
                ],
            ],
        ]);
    }
}
