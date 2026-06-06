<?php

use Illuminate\Http\Request;
use Illuminate\Support\Facades\Route;
use App\Http\Controllers\Api\AuthController;
use App\Http\Controllers\Api\PostureController;

// AUTH ROUTES (Public)
Route::post('/login', [AuthController::class, 'login']);
Route::post('/register', [AuthController::class, 'register']);

// PROTECTED ROUTES (Require Auth Token)
Route::middleware('auth:sanctum')->group(function () {
    Route::get('/user', function (Request $request) {
        return $request->user();
    });
    Route::post('/logout', [AuthController::class, 'logout']);
});

// POSTURE API ROUTES (Public — for ESP32, Worker & Dashboard)
// --- Dashboard ---
Route::get('/dashboard/summary', [PostureController::class, 'getDashboardSummary']);

// --- Devices ---
Route::get('/devices', [PostureController::class, 'getDevices']);
Route::post('/devices', [PostureController::class, 'createDevice']);
Route::post('/devices/{device_id}/heartbeat', [PostureController::class, 'deviceHeartbeat']);

// --- Patients ---
Route::get('/patients', [PostureController::class, 'getPatients']);
Route::post('/patients', [PostureController::class, 'createPatient']);

// --- Sessions ---
Route::get('/sessions', [PostureController::class, 'getSessions']);
Route::post('/sessions/start', [PostureController::class, 'startSession']);
Route::post('/sessions/{id}/end', [PostureController::class, 'endSession']);

// --- Posture Readings (Sensor Data) ---
Route::get('/readings', [PostureController::class, 'getReadings']);
Route::post('/readings', [PostureController::class, 'storeReading']);
Route::post('/readings/bulk', [PostureController::class, 'storeBulkReadings']);

// --- Alerts ---
Route::get('/alerts', [PostureController::class, 'getAlerts']);
Route::post('/alerts', [PostureController::class, 'createAlert']);

// --- Vibration Settings (MQTT Publish to ESP32) ---
Route::get('/vibro/settings', [PostureController::class, 'getVibroSettings']);
Route::post('/vibro/settings', [PostureController::class, 'setVibroSettings']);

// --- Tolerance Settings (MQTT Publish to ESP32) ---
Route::get('/tolerance/settings', [PostureController::class, 'getToleranceSettings']);
Route::post('/tolerance/settings', [PostureController::class, 'setToleranceSettings']);
