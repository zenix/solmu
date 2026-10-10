// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * MQTT verification helper — wraps mqtt.js for test assertions.
 * Parallels common.sh's mqtt_subscribe_bg / mqtt_wait_result / mqtt_publish.
 */

import mqtt, { type MqttClient, type IClientOptions } from 'mqtt'

export interface MqttHelperOptions {
  brokerUrl?: string
  connectTimeout?: number
}

/** Handle returned by subscribeBg — await `.ready` before publishing. */
export interface SubscriptionHandle extends PromiseLike<string> {
  /** Resolves when the broker confirms the subscription. */
  ready: Promise<void>
  /** Resolves with the first matching message payload. */
  result: Promise<string>
  catch: Promise<string>['catch']
}

export class MqttHelper {
  private client: MqttClient | null = null
  private brokerUrl: string

  constructor(options: MqttHelperOptions = {}) {
    const host = process.env.MQTT_HOST ?? 'localhost'
    const port = process.env.MQTT_PORT ?? '1883'
    this.brokerUrl = options.brokerUrl ?? `mqtt://${host}:${port}`
  }

  /** Connect to the MQTT broker. */
  async connect(): Promise<void> {
    if (this.client?.connected) return

    return new Promise<void>((resolve, reject) => {
      const opts: IClientOptions = {
        connectTimeout: 5_000,
        reconnectPeriod: 0, // no auto-reconnect in tests
      }
      this.client = mqtt.connect(this.brokerUrl, opts)

      this.client.on('connect', () => resolve())
      this.client.on('error', (err) => reject(err))

      setTimeout(() => reject(new Error(`MQTT connect timeout to ${this.brokerUrl}`)), 10_000)
    })
  }

  /** Disconnect from the broker. Safe to call if already disconnected. */
  async disconnect(): Promise<void> {
    if (!this.client) return
    return new Promise<void>((resolve) => {
      this.client!.end(false, {}, () => {
        this.client = null
        resolve()
      })
    })
  }

  /** Publish a message to a topic. */
  async publish(topic: string, payload: string | Buffer, qos: 0 | 1 | 2 = 0): Promise<void> {
    if (!this.client?.connected) {
      throw new Error('MQTT not connected — call connect() first')
    }
    return new Promise<void>((resolve, reject) => {
      this.client!.publish(topic, payload, { qos }, (err) => {
        if (err) reject(err)
        else resolve()
      })
    })
  }

  /**
   * Subscribe to a topic and return a handle with:
   * - `ready`: resolves when the subscription is confirmed by the broker
   * - `result`: resolves with the first matching message payload
   *
   * Usage:
   *   const sub = mqtt.subscribeBg(topic, 30_000)
   *   await sub.ready   // wait for broker to confirm subscription
   *   await mqtt.publish(topic, payload)
   *   const msg = await sub.result
   *
   * For backward-compat, the return value is also a thenable (Promise<string>)
   * so `await mqtt.subscribeBg(...)` still works — but callers should prefer
   * checking `.ready` before publishing to avoid race conditions.
   */
  subscribeBg(
    topic: string,
    timeoutMs: number = 30_000,
    predicate?: (payload: string) => boolean,
  ): SubscriptionHandle {
    if (!this.client?.connected) {
      throw new Error('MQTT not connected — call connect() first')
    }

    let resolveReady: () => void
    const ready = new Promise<void>((r) => { resolveReady = r })

    const result = new Promise<string>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.client?.unsubscribe(topic)
        reject(new Error(`Timeout waiting for message on "${topic}" after ${timeoutMs}ms`))
      }, timeoutMs)

      const handler = (receivedTopic: string, message: Buffer) => {
        if (receivedTopic !== topic && !mqttTopicMatch(topic, receivedTopic)) return
        const payload = message.toString('utf-8')
        if (predicate && !predicate(payload)) return

        clearTimeout(timer)
        this.client?.removeListener('message', handler)
        this.client?.unsubscribe(topic)
        resolve(payload)
      }

      this.client!.subscribe(topic, { qos: 0 }, (err) => {
        if (err) {
          clearTimeout(timer)
          reject(err)
          return
        }
        this.client!.on('message', handler)
        resolveReady!()
      })
    })

    // Make it thenable so `await subscribeBg(...)` still works as before
    return {
      ready,
      result,
      then: result.then.bind(result),
      catch: result.catch.bind(result),
    } as SubscriptionHandle
  }

  /**
   * Assert that no message arrives on the given topic within the timeout.
   * Optionally takes an action to perform after subscribing (e.g. publish something).
   */
  async assertNoMessage(
    topic: string,
    timeoutMs: number = 6_000,
    action?: () => Promise<void>,
  ): Promise<void> {
    if (!this.client?.connected) {
      throw new Error('MQTT not connected — call connect() first')
    }

    return new Promise<void>((resolve, reject) => {
      let received = false

      const handler = (receivedTopic: string, message: Buffer) => {
        if (receivedTopic !== topic && !mqttTopicMatch(topic, receivedTopic)) return
        received = true
        clearTimeout(timer)
        this.client?.removeListener('message', handler)
        this.client?.unsubscribe(topic)
        reject(new Error(
          `Unexpected message on "${topic}": ${message.toString('utf-8').substring(0, 200)}`,
        ))
      }

      const timer = setTimeout(() => {
        this.client?.removeListener('message', handler)
        this.client?.unsubscribe(topic)
        if (!received) resolve()
      }, timeoutMs)

      this.client!.subscribe(topic, { qos: 0 }, async (err) => {
        if (err) {
          clearTimeout(timer)
          reject(err)
          return
        }
        this.client!.on('message', handler)
        if (action) {
          try {
            await action()
          } catch (e) {
            clearTimeout(timer)
            this.client?.removeListener('message', handler)
            this.client?.unsubscribe(topic)
            reject(e)
          }
        }
      })
    })
  }

  /**
   * Wait for an acknowledgment message (e.g. on config/ack) with optional status check.
   */
  async waitForAck(
    topic: string,
    timeoutMs: number = 30_000,
    statusCheck?: (payload: Record<string, unknown>) => boolean,
  ): Promise<string> {
    return this.subscribeBg(topic, timeoutMs, (raw) => {
      if (!statusCheck) return true
      try {
        const parsed = JSON.parse(raw)
        return statusCheck(parsed)
      } catch {
        return false
      }
    })
  }

  /**
   * Collect all messages on a topic for a given duration.
   */
  async collectMessages(
    topic: string,
    durationMs: number = 5_000,
  ): Promise<string[]> {
    if (!this.client?.connected) {
      throw new Error('MQTT not connected — call connect() first')
    }

    const messages: string[] = []

    return new Promise<string[]>((resolve, reject) => {
      const handler = (receivedTopic: string, message: Buffer) => {
        if (receivedTopic !== topic && !mqttTopicMatch(topic, receivedTopic)) return
        messages.push(message.toString('utf-8'))
      }

      this.client!.subscribe(topic, { qos: 0 }, (err) => {
        if (err) {
          reject(err)
          return
        }
        this.client!.on('message', handler)

        setTimeout(() => {
          this.client?.removeListener('message', handler)
          this.client?.unsubscribe(topic)
          resolve(messages)
        }, durationMs)
      })
    })
  }

  /**
   * Subscribe to a response topic, then publish repeatedly to an input topic
   * until a response arrives. Useful after config push when the device needs
   * time to apply the config and subscribe to its ingress topic.
   */
  async publishUntilResponse(opts: {
    pubTopic: string
    pubPayload: string | Buffer
    subTopic: string
    timeoutMs?: number
    intervalMs?: number
  }): Promise<string> {
    const { pubTopic, pubPayload, subTopic, timeoutMs = 30_000, intervalMs = 2_000 } = opts

    const sub = this.subscribeBg(subTopic, timeoutMs)
    await sub.ready

    const timer = setInterval(() => {
      this.publish(pubTopic, pubPayload).catch(() => {})
    }, intervalMs)

    // Publish immediately as well
    await this.publish(pubTopic, pubPayload)

    try {
      return await sub.result
    } finally {
      clearInterval(timer)
    }
  }

  get isConnected(): boolean {
    return this.client?.connected === true
  }
}

/**
 * Simple MQTT topic matching (handles + and # wildcards).
 */
function mqttTopicMatch(pattern: string, topic: string): boolean {
  const patternParts = pattern.split('/')
  const topicParts = topic.split('/')

  for (let i = 0; i < patternParts.length; i++) {
    if (patternParts[i] === '#') return true
    if (patternParts[i] === '+') continue
    if (i >= topicParts.length || patternParts[i] !== topicParts[i]) return false
  }

  return patternParts.length === topicParts.length
}
