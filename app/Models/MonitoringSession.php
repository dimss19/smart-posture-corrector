<?php

namespace App\Models;

use Illuminate\Database\Eloquent\Model;

class MonitoringSession extends Model
{
    protected $fillable = [
        'patient_id',
        'device_a_id',
        'device_b_id',
        'started_at',
        'ended_at',
        'duration_minutes',
        'avg_score',
        'alert_count',
    ];

    protected $casts = [
        'started_at' => 'datetime',
        'ended_at' => 'datetime',
    ];

    public function patient()
    {
        return $this->belongsTo(Patient::class);
    }

    public function deviceA()
    {
        return $this->belongsTo(Device::class, 'device_a_id');
    }

    public function deviceB()
    {
        return $this->belongsTo(Device::class, 'device_b_id');
    }

    public function readings()
    {
        return $this->hasMany(PostureReading::class, 'session_id');
    }

    public function alerts()
    {
        return $this->hasMany(Alert::class, 'session_id');
    }

    /**
     * Return the current open session, or start one for live monitoring.
     */
    public static function ensureActive(): self
    {
        $session = static::whereNull('ended_at')->latest('started_at')->first();
        if ($session) {
            return $session;
        }

        $patient = Patient::first();
        if (!$patient) {
            $patient = Patient::create([
                'name' => 'Default Patient',
                'email' => 'default@smartposture.local',
            ]);
        }

        $deviceA = Device::where('type', 'sensor_a')->orderByDesc('last_seen_at')->first()
            ?? Device::where('device_id', 'like', '%SENSOR-A%')->orderByDesc('last_seen_at')->first();
        $deviceB = Device::where('type', 'sensor_b')->orderByDesc('last_seen_at')->first()
            ?? Device::where('device_id', 'like', '%SENSOR-B%')->orderByDesc('last_seen_at')->first();

        return static::create([
            'patient_id' => $patient->id,
            'device_a_id' => $deviceA?->id,
            'device_b_id' => $deviceB?->id,
            'started_at' => now(),
        ]);
    }
}
